#include "hal/sr08_hal.h"
#include "supervisor/app_counter.h"
#include "supervisor/supervisor.h"

void supervisor_init(void)
{
    sr08_display_power(true);   // panel policy is the supervisor's
    app_counter_init();
}

void supervisor_step(void)
{
    sr08_touch_event_t e;
    while (sr08_poll_touch_event(&e)) {
        // Recognizer arrives in Task 5.
    }
    app_counter_step();
}
