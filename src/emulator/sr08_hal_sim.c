// sr08_hal_sim.c — the emulator backend. All state, no hardware.
#include <string.h>

#include "hal/sr08_hal.h"
#include "emulator/sr08_hal_sim.h"

#define TOUCH_QUEUE_CAP 8u

static struct {
    uint8_t  seg[5];
    bool     heart, shoes;
    bool     power;
    uint32_t now_ms;
    uint16_t battery_mv;
    bool     battery_pending;
    sr08_touch_event_t queue[TOUCH_QUEUE_CAP];
    unsigned q_head, q_len;
} sim;

void sr08_hal_init(void)
{
    memset(&sim, 0, sizeof sim);
    sim.battery_mv = 3800;
}

void sr08_display_write(const uint8_t seg[5]) { memcpy(sim.seg, seg, 5); }
void sr08_display_power(bool on)              { sim.power = on; }
void sr08_icons_write(bool heart, bool shoes) { sim.heart = heart; sim.shoes = shoes; }

void sr08_display_read(uint8_t out_seg[5])    { memcpy(out_seg, sim.seg, 5); }
void sr08_icons_read(bool *out_heart, bool *out_shoes)
{
    *out_heart = sim.heart;
    *out_shoes = sim.shoes;
}
bool sr08_power_read(void)                    { return sim.power; }

bool sr08_poll_touch_event(sr08_touch_event_t *out)
{
    if (sim.q_len == 0) return false;
    *out = sim.queue[sim.q_head];
    sim.q_head = (sim.q_head + 1u) % TOUCH_QUEUE_CAP;
    sim.q_len--;
    return true;
}

void sr08_touch_inject(bool down)
{
    if (sim.q_len == TOUCH_QUEUE_CAP) return;  // drop; tests never queue this deep
    unsigned tail = (sim.q_head + sim.q_len) % TOUCH_QUEUE_CAP;
    sim.queue[tail].down  = down;
    sim.queue[tail].at_ms = sim.now_ms;
    sim.q_len++;
}

uint32_t sr08_now_ms(void) { return sim.now_ms; }

void sr08_request_battery_read(void) { sim.battery_pending = true; }
bool sr08_battery_read_complete(uint16_t *out_mv)
{
    if (!sim.battery_pending) return false;
    sim.battery_pending = false;
    *out_mv = sim.battery_mv;
    return true;
}

// -- puppet strings -------------------------------------------
void sim_clock_advance(uint32_t ms)  { sim.now_ms += ms; }
void sim_set_battery_mv(uint16_t mv) { sim.battery_mv = mv; }
