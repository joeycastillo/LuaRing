// face.c — the guest. v0 stub (Task 1): proves the platform end-to-end.
// Replaced by the real watch face in Task 2.
// src/guest/ rule: this file includes sr08_script_api.h and NOTHING else.
#include "api/sr08_script_api.h"

void guest_init(void)
{
    script_display_power(true);
    script_show_text("SR08");
}

uint32_t guest_step(void)
{
    script_gesture_t g;
    while (script_poll_gesture(&g)) { /* stub: gestures ignored */ }

    if (script_text_updated()) {
        char buf[33];
        script_get_text(buf, sizeof buf);
        script_show_text(buf);
    }
    return GUEST_WAKE_ON_EVENT;
}
