#include "hal/sr08_hal.h"
#include "supervisor/supervisor.h"

void supervisor_init(void)
{
    sr08_display_power(true);   // panel policy is the supervisor's
}

void supervisor_step(void)
{
    sr08_touch_event_t e;
    while (sr08_poll_touch_event(&e)) {
        // No consumer yet; the recognizer arrives in Task 5.
    }
}
