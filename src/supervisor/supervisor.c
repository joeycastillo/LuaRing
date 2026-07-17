#include "api/sr08_script_api.h"
#include "hal/sr08_hal.h"
#include "supervisor/clock.h"
#include "supervisor/gesture.h"
#include "supervisor/script_api_sup.h"
#include "supervisor/supervisor.h"

// Guest scheduler (spec §4.1): the guest runs only on deadline or event.
static uint32_t wake_at_ms;
static bool     wake_event_only;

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

void supervisor_init(void)
{
    sr08_display_power(true);   // panel policy is the supervisor's
    gesture_init();
    clock_init();
    sapi_init();
    guest_init();
    schedule(guest_step());
}

// Fixed order (spec §4.1): edges -> recognizer -> forward -> tick -> guest.
void supervisor_step(void)
{
    sr08_touch_event_t e;
    while (sr08_poll_touch_event(&e)) gesture_feed(&e);
    gesture_step(sr08_now_ms());

    if (gesture_abort_pending()) {
        // D17 abort: fresh guest, display on, staged input discarded.
        sapi_drain_gestures();
        sr08_display_power(true);
        guest_init();
        schedule(guest_step());
        return;
    }

    sr08_gesture_t g;
    while (gesture_poll(&g)) sapi_forward_gesture(g);

    sapi_tick();

    if (sapi_take_event() || deadline_due())
        schedule(guest_step());
}
