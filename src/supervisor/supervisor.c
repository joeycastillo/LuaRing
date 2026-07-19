#include <string.h>

#include "api/sr08_script_api.h"
#include "hal/sr08_hal.h"
#include "supervisor/clock.h"
#include "supervisor/gesture.h"
#include "supervisor/guest.h"
#include "supervisor/hid.h"
#include "supervisor/loader.h"
#include "supervisor/pairing.h"
#include "supervisor/script_api_sup.h"
#include "supervisor/shell.h"
#include "supervisor/supervisor.h"
#include "supervisor/vm_guest.h"
#include "vm/rbc.h"   // rbc_crc32 for supervisor_stage_blob

// Guest scheduler (spec §4.1): the guest runs only on deadline or event.
static uint32_t wake_at_ms;
static bool     wake_event_only;
static bool     running;   // stop/start verbs (D17's BLE half, 3b)

// The guest selector (Phase 5; rewired at the interim): the idle shell
// is the boot default; `run` (or the shell's modal) swaps in the VM.
// The scheduler below only ever sees the vtable.
static const guest_vtable_t *active_guest = &SHELL_GUEST;

const guest_vtable_t *supervisor_active_guest(void) { return active_guest; }

// -- Supervisor status (interim I3): one struct, one writer, one dot. --

static struct { char text[6]; sr08_light_t light; uint16_t line; } status;

void supervisor_status_set(const char *text, sr08_light_t light)
{
    strncpy(status.text, text, sizeof status.text - 1);
    status.text[sizeof status.text - 1] = '\0';
    status.light = light;
    status.line = 0;
    // One dot, ever: the tri-state makes both-lit unrepresentable.
    sr08_icons_write(light == SR08_LIGHT_FAULT, light == SR08_LIGHT_OK);
}

void         supervisor_status_line_set(uint16_t line) { status.line = line; }
const char  *supervisor_status_text(void)  { return status.text; }
sr08_light_t supervisor_status_light(void) { return status.light; }
uint16_t     supervisor_status_line(void)  { return status.line; }

// The display vocabulary for the trap kinds (interim §3): the red dot
// says "fault", so the names spend their glyphs on the cause. The
// console's `status` verb keeps the numeric kind + pc for diagnosis.
static const char *trap_name(int kind)
{
    switch (kind) {
    case VM_TRAP_DIV0:      return "div0";
    case VM_TRAP_TYPE:      return "Etype";
    case VM_TRAP_CALLDEPTH: return "DEPTH";
    case VM_TRAP_STACK:     return "STACK";
    case VM_TRAP_SCRATCH:   return "NOMEM";
    case VM_TRAP_SYSCALL:   return "Esys";
    case VM_TRAP_PC:        return "PCErr";
    case VM_TRAP_BADOP:     return "BADOP";
    case VM_TRAP_OPERAND:   return "TRUNC";
    case VM_TRAP_CONST:     return "C_OOR";
    case VM_TRAP_GLOBAL:    return "G_OOR";
    case VM_TRAP_LOCAL:     return "L_OOR";
    default:                return "Efalt";
    }
}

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

    if (active_guest == &SHELL_GUEST) {
        // The modal's deferred handoff (interim §2): the confirming tap
        // parked a request; act on it now that the step has returned.
        if (shell_take_rerun() && vm_guest_ready()) {
            supervisor_status_set("run", SR08_LIGHT_NONE);
            supervisor_set_guest(&VM_GUEST);
        }
        if (shell_take_pair()) {
            sup_pair_open();
            supervisor_status_set("PAIr", SR08_LIGHT_OK);
        }
        if (shell_take_reboot())
            sr08_reboot();   // full reset: clears the bond, drops links (never returns on the ring)
        if (shell_take_safeboot()) {
            // A5: the offer resolves into the state — arm the mark, then
            // the same full reset as boot? (never returns on the ring;
            // the sim counts it and `boot` consumes the mark).
            sr08_safeboot_arm();
            sr08_reboot();
        }
        return;
    }
    if (active_guest != &VM_GUEST) return;

    vm_result_t r = vm_guest_last_result();
    if (r == VM_EXITED) {
        supervisor_status_set("done", SR08_LIGHT_OK);
        supervisor_set_guest(&SHELL_GUEST);   // its init shows the news
    } else if (r == VM_FAULT) {
        supervisor_status_set(trap_name(vm_guest_fault_kind()), SR08_LIGHT_FAULT);
        supervisor_status_line_set(vm_guest_fault_line());
        supervisor_set_guest(&SHELL_GUEST);   // the shell displays the fault
    }
}

void supervisor_init(void)
{
    running = true;
    // A4: the boot announces its rung. SAFE (rung 1) must never claim to
    // be the locked ring — the one thing an unencrypted ring can't do.
    supervisor_status_set(sr08_safeboot_active() ? "SAFE" : "READY", SR08_LIGHT_OK);
    sr08_display_power(true);   // panel policy is the supervisor's
    gesture_init();
    clock_init();
    sapi_init();
    sup_hid_init();
    sup_pair_init();
    sapi_i2c_quiesce();   // S6: boot from a known bus state
    active_guest->init();
    pump_guest();
}

void supervisor_stop(void)
{
    if (!running) return;
    running = false;
    if (active_guest == &VM_GUEST) {
        sapi_i2c_quiesce();   // S6: stop terminates too (start re-inits, never resumes)
        sup_hid_release_all();   // B4: no key survives a stopped guest
        sup_hid_disarm();        // 9.5: console identity + drop the HID host
    }
    sr08_display_power(false);
}

void supervisor_start(void)
{
    if (running) return;
    running = true;
    gesture_init();
    sapi_drain_gestures();
    sup_hid_event_drain();   // B12: a restarted guest inherits no stale transitions
    sr08_display_power(true);
    active_guest->init();
    pump_guest();
}

void supervisor_set_guest(const guest_vtable_t *g)
{
    if (active_guest == &VM_GUEST) {
        sapi_i2c_quiesce();   // S6: the script's bus state dies with it
        sup_hid_release_all();   // B4: ...and so does its keyboard state
        sup_hid_disarm();        // 9.5: console identity + drop the HID host
    }
    active_guest = g;
    if (running) {
        sapi_drain_gestures();   // the new guest starts with clean input
        sup_hid_event_drain();   // B12: ...and no stale ladder transitions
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
        supervisor_set_guest(&SHELL_GUEST);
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
        sup_hid_event_drain();   // B12: the abort's fresh guest inherits no transitions
        sr08_display_power(true);
        if (active_guest != &SHELL_GUEST) {
            // Stopping a running script by hand is a normal exit (I4).
            supervisor_status_set("quit", SR08_LIGHT_OK);
            supervisor_set_guest(&SHELL_GUEST);
        } else {
            active_guest->init();
            pump_guest();
        }
        return;
    }

    sr08_gesture_t g;
    while (gesture_poll(&g)) sapi_forward_gesture(g);

    sapi_tick();

    if (sup_pair_tick(sr08_now_ms())) {
        // The ceremony text must not outlive the window. status.text
        // stores what was passed (uppercasing happens at render), so the
        // literal here matches the "PAIr" we set, case and all.
        if (strcmp(supervisor_status_text(), "PAIr") == 0)
            supervisor_status_set(sr08_safeboot_active() ? "SAFE" : "READY",
                                  SR08_LIGHT_OK);
        sapi_raise_event();                  // wake the shell to re-render
    }

    sup_hid_reconcile();   // Task 10: window open/close flips the HID identity

    if (sapi_take_event() || deadline_due())
        pump_guest();
}
