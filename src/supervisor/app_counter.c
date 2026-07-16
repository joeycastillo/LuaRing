// app_counter.c — the living content. Written against the gesture API,
// the font, and the display/icon writes. Never raw edges, never the sim.
#include <stdbool.h>
#include <stdint.h>

#include "hal/sr08_hal.h"
#include "supervisor/app_counter.h"
#include "supervisor/font.h"
#include "supervisor/gesture.h"

static uint32_t count;
static bool     held_shown;
static bool     dirty;

static void redraw(void)
{
    uint8_t seg[5] = { SR08_SEG_BLANK, SR08_SEG_BLANK, SR08_SEG_BLANK,
                       SR08_SEG_BLANK, SR08_SEG_BLANK };
    uint32_t v = count;
    int i = 4;
    do {
        seg[i--] = SR08_FONT_HEX[v % 10u];
        v /= 10u;
    } while (v != 0 && i >= 0);
    sr08_display_write(seg);
    sr08_icons_write(held_shown, false);
}

void app_counter_init(void)
{
    count = 0;
    held_shown = false;
    dirty = false;
    redraw();
}

void app_counter_step(void)
{
    sr08_gesture_t ge;
    while (gesture_poll(&ge)) {
        if (ge == SR08_GESTURE_TAP) count = (count + 1u) % 100000u;
        else                        count = 0;          // long-tap resets
        dirty = true;
    }

    bool held = gesture_held();
    if (held != held_shown) {
        held_shown = held;   // the heart mirrors contact
        dirty = true;
    }

    if (dirty) {
        redraw();
        dirty = false;
    }
}
