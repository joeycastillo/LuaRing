// app_counter.c — the living content. Written against the gesture API,
// the font, and the display/icon writes. Never raw edges, never the sim.
#include <stdbool.h>
#include <stdint.h>

#include "hal/sr08_hal.h"
#include "supervisor/app_counter.h"
#include "supervisor/font.h"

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
    // Gesture handling arrives in Task 5.
    if (dirty) {
        redraw();
        dirty = false;
    }
}
