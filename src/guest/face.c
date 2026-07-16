// face.c — the watch face. The reference guest (D15, parent spec).
// src/guest/ rule: this file includes sr08_script_api.h and NOTHING else.
#include "api/sr08_script_api.h"

// Auto-off is THIS SCRIPT's policy (parent §4.5), which is why this
// constant lives here and not in the supervisor's tuning.h.
#define FACE_TIMEOUT_MS 10000u

typedef enum { PAGE_TIME, PAGE_DATE, PAGE_BATT, PAGE_TEXT, PAGE_COUNT } page_t;

static page_t   page;
static bool     on;
static uint32_t last_activity_ms;

static void two_digits(char *dst, unsigned v)
{
    dst[0] = (char)('0' + (v / 10u) % 10u);
    dst[1] = (char)('0' + v % 10u);
}

static void render(void)
{
    char buf[41];
    script_datetime_t t;

    switch (page) {
    case PAGE_TIME:
        script_now(&t);
        two_digits(buf, t.hour);
        buf[2] = ' ';
        two_digits(buf + 3, t.minute);
        buf[5] = '\0';
        break;
    case PAGE_DATE:
        script_now(&t);
        two_digits(buf, t.month);
        buf[2] = ' ';
        two_digits(buf + 3, t.day);
        buf[5] = '\0';
        break;
    case PAGE_BATT: {
        unsigned mv = script_battery_mv();
        for (int i = 0; i < 5; i++) buf[i] = ' ';
        buf[5] = '\0';
        int i = 4;
        do {
            buf[i--] = (char)('0' + mv % 10u);
            mv /= 10u;
        } while (mv != 0 && i >= 0);
        break;
    }
    case PAGE_TEXT:
        script_get_text(buf, sizeof buf);
        if (buf[0] == '\0') {
            buf[0] = 'S'; buf[1] = 'R'; buf[2] = '0'; buf[3] = '8'; buf[4] = '\0';
        }
        break;
    default:
        buf[0] = '\0';
        break;
    }
    script_show_text(buf);
}

void guest_init(void)
{
    page = PAGE_TIME;
    on = true;
    last_activity_ms = script_millis();   // boot anchors the timeout (spec §5)
    script_display_power(true);
    render();
}

static uint32_t next_deadline(void)
{
    if (!on) return GUEST_WAKE_ON_EVENT;

    uint32_t idle = (uint32_t)(script_millis() - last_activity_ms);
    uint32_t to_off = (idle >= FACE_TIMEOUT_MS) ? 0 : FACE_TIMEOUT_MS - idle;

    if (page == PAGE_TIME) {
        script_datetime_t t;
        script_now(&t);
        uint32_t to_tick = (60u - t.second) * 1000u;
        return to_off < to_tick ? to_off : to_tick;
    }
    return to_off;
}

uint32_t guest_step(void)
{
    uint32_t now = script_millis();

    script_gesture_t g;
    while (script_poll_gesture(&g)) {
        if (!on) {
            // Wake: any gesture lights TIME and is consumed (spec §5).
            on = true;
            page = PAGE_TIME;
            script_display_power(true);
        } else if (g == SCRIPT_GESTURE_LONG_TAP) {
            on = false;
            script_display_power(false);
        } else {
            page = (page_t)((page + 1u) % PAGE_COUNT);
        }
        last_activity_ms = now;
    }

    if (script_text_updated()) {
        if (!on) {
            on = true;
            script_display_power(true);   // a push lights the ring (spec §5)
        }
        page = PAGE_TEXT;
        last_activity_ms = now;
    }

    if (on) {
        if ((uint32_t)(now - last_activity_ms) >= FACE_TIMEOUT_MS) {
            on = false;                    // auto-off; redraws never reset it
            script_display_power(false);
        } else {
            render();                      // P3a-12 makes unchanged redraws free
        }
    }

    return next_deadline();
}
