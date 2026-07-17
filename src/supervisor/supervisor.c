#include "api/sr08_script_api.h"
#include "hal/sr08_hal.h"
#include "supervisor/clock.h"
#include "supervisor/gesture.h"
#include "supervisor/guest.h"
#include "supervisor/loader.h"
#include "supervisor/script_api_sup.h"
#include "supervisor/supervisor.h"
#include "supervisor/vm_guest.h"
#include "vm/rbc.h"   // rbc_crc32 for supervisor_stage_blob

// Guest scheduler (spec §4.1): the guest runs only on deadline or event.
static uint32_t wake_at_ms;
static bool     wake_event_only;
static bool     running;   // stop/start verbs (D17's BLE half, 3b)

// The guest selector (Phase 5): the face is the boot default; `run`
// swaps in the VM. The scheduler below only ever sees the vtable.
const guest_vtable_t FACE_GUEST = { guest_init, guest_step };
static const guest_vtable_t *active_guest = &FACE_GUEST;

const guest_vtable_t *supervisor_active_guest(void) { return active_guest; }

static void schedule(uint32_t r)
{
    if (r == GUEST_WAKE_ON_EVENT) {
        wake_event_only = true;
        return;
    }
    wake_event_only = false;
    wake_at_ms = sr08_now_ms() + r;
}

static bool deadline_due(void)
{
    if (wake_event_only) return false;
    return (uint32_t)(sr08_now_ms() - wake_at_ms) <= 0x7FFFFFFFu;
}

// One pump for every guest step: schedule the next wake, then — if the
// guest is the VM — react to how it ended (D5's fault/done signalling,
// spec §2.4). EXITED hands back to the face; FAULT lights the icon,
// shows ERR, and HOLDS (the author is at their Mac; the console has the
// trap detail). Recursion bottoms out: the face has no outcome.
static void pump_guest(void)
{
    schedule(active_guest->step());
    if (active_guest != &VM_GUEST) return;
    vm_result_t r = vm_guest_last_result();
    if (r == VM_EXITED) {
        sr08_icons_write(false, true);
        script_show_text("DONE");
        supervisor_set_guest(&FACE_GUEST);
    } else if (r == VM_FAULT) {
        sr08_icons_write(true, false);
        sr08_display_power(true);   // the signal must be visible
        script_show_text("ERR");
    }
}

void supervisor_init(void)
{
    running = true;
    sr08_display_power(true);   // panel policy is the supervisor's
    gesture_init();
    clock_init();
    sapi_init();
    active_guest->init();
    pump_guest();
}

void supervisor_stop(void)
{
    if (!running) return;
    running = false;
    sr08_display_power(false);
}

void supervisor_start(void)
{
    if (running) return;
    running = true;
    gesture_init();
    sapi_drain_gestures();
    sr08_display_power(true);
    active_guest->init();
    pump_guest();
}

void supervisor_set_guest(const guest_vtable_t *g)
{
    active_guest = g;
    if (running) {
        sapi_drain_gestures();   // the new guest starts with clean input
        active_guest->init();
        pump_guest();
    }
}

bool supervisor_running(void) { return running; }

bool supervisor_stage_blob(const uint8_t *blob, uint32_t len, const char **err)
{
    const uint8_t *staged;
    size_t staged_len;

    if (active_guest == &VM_GUEST)
        supervisor_set_guest(&FACE_GUEST);
    if (!loader_begin(len) || !loader_chunk(blob, len) ||
        !loader_end(rbc_crc32(blob, len), &staged, &staged_len)) {
        *err = "staging failed (size)";
        return false;
    }
    return vm_guest_load(staged, staged_len, err);
}

uint32_t supervisor_ms_to_deadline(void)
{
    if (!running || wake_event_only) return 0xFFFFFFFFu;
    uint32_t now = sr08_now_ms();
    return ((uint32_t)(now - wake_at_ms) <= 0x7FFFFFFFu) ? 0u
                                                         : (uint32_t)(wake_at_ms - now);
}

// Fixed order (spec §4.1): edges -> recognizer -> forward -> tick -> guest.
void supervisor_step(void)
{
    if (!running) {
        // Guest detached: drain-and-discard (bounded by the 8-deep queue).
        sr08_touch_event_t d;
        while (sr08_poll_touch_event(&d)) {}
        return;
    }

    sr08_touch_event_t e;
    while (sr08_poll_touch_event(&e)) gesture_feed(&e);
    gesture_step(sr08_now_ms());

    if (gesture_abort_pending()) {
        // D17 abort: the supervisor takes the ring back — a fresh face,
        // or, if a pushed script holds the ring, the face again (the one
        // human input always escapes the guest; invariant 3). "Staged
        // input discarded" includes the recognizer's own pending gesture:
        // a long wait can emit LONG_TAP and the abort in the same step,
        // and the tap must not leak into the fresh guest.
        sr08_gesture_t pending;
        while (gesture_poll(&pending)) {}
        sapi_drain_gestures();
        sr08_display_power(true);
        if (active_guest != &FACE_GUEST) {
            supervisor_set_guest(&FACE_GUEST);
        } else {
            active_guest->init();
            pump_guest();
        }
        return;
    }

    sr08_gesture_t g;
    while (gesture_poll(&g)) sapi_forward_gesture(g);

    sapi_tick();

    if (sapi_take_event() || deadline_due())
        pump_guest();
}
