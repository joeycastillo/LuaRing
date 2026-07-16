#include "hal/sr08_hal.h"
#include "supervisor/app_counter.h"
#include "supervisor/gesture.h"
#include "supervisor/supervisor.h"

void supervisor_init(void)
{
    sr08_display_power(true);   // panel policy is the supervisor's
    gesture_init();
    app_counter_init();
}

// Fixed order (spec §6.2): drain edges -> recognizer clock -> app -> writes.
void supervisor_step(void)
{
    sr08_touch_event_t e;
    while (sr08_poll_touch_event(&e)) gesture_feed(&e);
    gesture_step(sr08_now_ms());
    app_counter_step();
}
