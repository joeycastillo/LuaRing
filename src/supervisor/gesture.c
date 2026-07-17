// gesture.c — edges in, meaning out. Pure function of (edges, now).
#include <string.h>

#include "supervisor/gesture.h"
#include "supervisor/tuning.h"

typedef enum { G_IDLE, G_HELD, G_FIRED, G_ABORTED } g_state_t;

#define GESTURE_QUEUE_CAP 4u

static struct {
    g_state_t      state;
    uint32_t       down_at;
    sr08_gesture_t queue[GESTURE_QUEUE_CAP];
    unsigned       q_head, q_len;
    bool           abort_pending;
} g;

static void emit(sr08_gesture_t ge)
{
    if (g.q_len == GESTURE_QUEUE_CAP) return;
    g.queue[(g.q_head + g.q_len) % GESTURE_QUEUE_CAP] = ge;
    g.q_len++;
}

void gesture_init(void) { memset(&g, 0, sizeof g); }

void gesture_feed(const sr08_touch_event_t *e)
{
    if (e->down) {
        if (g.state == G_IDLE) {
            g.state   = G_HELD;
            g.down_at = e->at_ms;
        }
    } else {
        if (g.state == G_HELD) {
            uint32_t held_ms = e->at_ms - g.down_at;
            emit(held_ms >= SR08_LONG_TAP_MS ? SR08_GESTURE_LONG_TAP
                                             : SR08_GESTURE_TAP);
        }
        g.state = G_IDLE;   // from G_FIRED: release emits nothing
    }
}

void gesture_step(uint32_t now_ms)
{
    if (g.state == G_HELD &&
        (uint32_t)(now_ms - g.down_at) >= SR08_LONG_TAP_MS) {
        emit(SR08_GESTURE_LONG_TAP);   // fires at threshold, while held
        g.state = G_FIRED;
    }

    // D17: the supervisor-reserved abort. Counted here, before forwarding -
    // the script never observes this hold (parent spec D18 note).
    // ONE abort per hold: G_ABORTED is excluded from this clause, else a
    // hold (or a stuck-low pad line) re-fires the abort every step and
    // guest_init pins the display on TIME forever (bench 2026-07-16).
    if ((g.state == G_HELD || g.state == G_FIRED) &&
        (uint32_t)(now_ms - g.down_at) >= SR08_ABORT_HOLD_MS) {
        g.abort_pending = true;
        g.state = G_ABORTED;   // the eventual release emits nothing
    }
}

bool gesture_abort_pending(void)
{
    bool a = g.abort_pending;
    g.abort_pending = false;
    return a;
}

bool gesture_poll(sr08_gesture_t *out)
{
    if (g.q_len == 0) return false;
    *out = g.queue[g.q_head];
    g.q_head = (g.q_head + 1u) % GESTURE_QUEUE_CAP;
    g.q_len--;
    return true;
}

bool gesture_held(void) { return g.state != G_IDLE; }
