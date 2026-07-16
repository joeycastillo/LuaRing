// script_api.c — implements the guest's world (sr08_script_api.h) and the
// supervisor hooks that feed it. The only bridge between the two contracts.
#include <string.h>

#include "api/sr08_script_api.h"
#include "hal/sr08_hal.h"
#include "supervisor/clock.h"
#include "supervisor/font.h"
#include "supervisor/script_api_sup.h"
#include "supervisor/tuning.h"

#define SHOWN_CAP 40u   // marquee store (spec §4.3)
#define PUSH_CAP  33u   // 32 chars + NUL
#define GQ_CAP    4u

static struct {
    char     shown[SHOWN_CAP + 1];   // uppercased current text
    unsigned len, offset;
    uint32_t last_scroll_ms;

    uint16_t batt_mv;                // 0 until first completion
    bool     batt_pending;
    uint32_t batt_read_ms;

    script_gesture_t gq[GQ_CAP];
    unsigned gq_head, gq_len;

    char push[PUSH_CAP];
    bool push_updated;

    bool event;                      // scheduler wake flag
} sa;

static char up(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static void render_window(void)
{
    uint8_t seg[5];
    if (sa.len <= 5) {
        for (int i = 0; i < 5; i++)
            seg[i] = (i < (int)sa.len) ? font_glyph(sa.shown[i]) : 0x00;
    } else {
        unsigned span = sa.len + 3u;   // text + 3-space wrap gap
        for (int i = 0; i < 5; i++) {
            unsigned idx = (sa.offset + (unsigned)i) % span;
            seg[i] = (idx < sa.len) ? font_glyph(sa.shown[idx]) : 0x00;
        }
    }
    sr08_display_write(seg);
}

// -- guest-facing (sr08_script_api.h) -------------------------

void script_show_text(const char *s)
{
    char upbuf[SHOWN_CAP + 1];
    unsigned n = 0;
    for (; s[n] != '\0' && n < SHOWN_CAP; n++) upbuf[n] = up(s[n]);
    upbuf[n] = '\0';
    if (strcmp(upbuf, sa.shown) == 0) return;   // P3a-12: idempotent
    memcpy(sa.shown, upbuf, n + 1u);
    sa.len = n;
    sa.offset = 0;
    sa.last_scroll_ms = sr08_now_ms();
    render_window();
}

void script_display_power(bool on) { sr08_display_power(on); }

void script_now(script_datetime_t *out) { clock_now(out); }

uint32_t script_millis(void) { return sr08_now_ms(); }

uint16_t script_battery_mv(void) { return sa.batt_mv; }

bool script_poll_gesture(script_gesture_t *out)
{
    if (sa.gq_len == 0) return false;
    *out = sa.gq[sa.gq_head];
    sa.gq_head = (sa.gq_head + 1u) % GQ_CAP;
    sa.gq_len--;
    return true;
}

bool script_text_updated(void)
{
    bool u = sa.push_updated;
    sa.push_updated = false;
    return u;
}

void script_get_text(char *buf, size_t cap)
{
    if (cap == 0) return;
    strncpy(buf, sa.push, cap - 1u);
    buf[cap - 1u] = '\0';
}

// -- supervisor-side hooks -------------------------------------

void sapi_init(void)
{
    memset(&sa, 0, sizeof sa);
    sr08_request_battery_read();
    sa.batt_pending = true;
    sa.batt_read_ms = sr08_now_ms();
}

void sapi_tick(void)
{
    uint32_t now = sr08_now_ms();

    // Marquee: advance while powered; paused (not accumulated) while off.
    if (sa.len > 5u) {
        if (!sr08_power_read()) {
            sa.last_scroll_ms = now;
        } else {
            while ((uint32_t)(now - sa.last_scroll_ms) >= SR08_SCROLL_MS) {
                sa.last_scroll_ms += SR08_SCROLL_MS;
                sa.offset = (sa.offset + 1u) % (sa.len + 3u);
                render_window();
            }
        }
    }

    // Battery cache: complete a pending read, else refresh when stale.
    if (sa.batt_pending) {
        uint16_t mv;
        if (sr08_battery_read_complete(&mv)) {
            sa.batt_mv = mv;
            sa.batt_pending = false;
        }
    } else if ((uint32_t)(now - sa.batt_read_ms) >= SR08_BATTERY_STALE_MS) {
        sr08_request_battery_read();
        sa.batt_pending = true;
        sa.batt_read_ms = now;
    }
}

void sapi_forward_gesture(sr08_gesture_t g)
{
    // D17 filter point: pass-through in 3a. The abort-hold reservation
    // (parent Q3) lands HERE at Phase 3b — nowhere else.
    // A dropped gesture must not raise the event flag: waking the guest
    // with no data would matter once 3b polls faster than guests drain.
    script_gesture_t sg = (g == SR08_GESTURE_LONG_TAP) ? SCRIPT_GESTURE_LONG_TAP
                                                       : SCRIPT_GESTURE_TAP;
    if (sa.gq_len < GQ_CAP) {
        sa.gq[(sa.gq_head + sa.gq_len) % GQ_CAP] = sg;
        sa.gq_len++;
        sa.event = true;
    }
}

bool sapi_push_text(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > PUSH_CAP - 1u) return false;
    memcpy(sa.push, s, n + 1u);
    sa.push_updated = true;
    sa.event = true;
    return true;
}

void sapi_raise_event(void) { sa.event = true; }

bool sapi_take_event(void)
{
    bool e = sa.event;
    sa.event = false;
    return e;
}

// Bounded busy-poll: fine on the sim, which completes on the first poll.
// The 3b GATT port must NOT inherit this loop — a slow ADC here would
// spin without yielding to the BLE stack (invariant 2). Rework to
// request-now/reply-on-complete when this file meets real hardware.
bool sapi_battery_force(uint16_t *out_mv)
{
    bool done = false;
    sr08_request_battery_read();
    for (int i = 0; i < 1000 && !done; i++)
        done = sr08_battery_read_complete(out_mv);
    if (done) {
        sa.batt_mv = *out_mv;          // the verb refreshes the cache too
        sa.batt_pending = false;
        sa.batt_read_ms = sr08_now_ms();
    }
    return done;
}
