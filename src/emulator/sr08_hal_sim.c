// sr08_hal_sim.c — the emulator backend. All state, no hardware.
#include <stdio.h>
#include <string.h>

#include "hal/sr08_hal.h"
#include "emulator/sr08_hal_sim.h"
#include "supervisor/hid.h"   // sim host feeds supervisor hooks (console precedent)

#define TOUCH_QUEUE_CAP 8u

static struct {
    uint8_t  seg[5];
    bool     fault, done;
    bool     power;
    uint32_t now_ms;
    uint16_t battery_mv;
    bool     battery_pending;
    sr08_touch_event_t queue[TOUCH_QUEUE_CAP];
    unsigned q_head, q_len;
    struct { uint8_t regs[256]; uint8_t ptr; } i2c_dev[2];   // [0]=0x18, [1]=0x44
    uint8_t accel_shadow[6];   // pending OUT bank; visible only after a 0x28 touch
    int  i2c_wedge;   // 0 off, 1 soft (recover clears), 2 hard (recover fails)
    bool p30;
    int  ble_held;    // reports enqueued while the wire is held (Task 4)
    bool ble_txhold;  // true = defer tx completions until released
    bool pair_window; // B7 pairing gate state (observability only)
    bool ble_hid_present;   // 9.5: the latched advertised identity (HID vs console)
    unsigned ble_disconnects;   // 9.5: supervisor-issued slot reclaims (observability)
    unsigned reboots;       // carousel boot? requests (observability; no real reset)
    bool safeboot_armed;    // the retained-RAM mark (A5)
    bool safeboot_active;   // this boot consumed the mark
} sim;

void sr08_hal_init(void)
{
    memset(&sim, 0, sizeof sim);
    sim.battery_mv = 3800;
    // The fake bus wears the real ring's discovered identity: the four
    // bench-verified ID bytes from hardware-reference §8, so pipe tests
    // and the hw smoke assert the same WHO_AM_I truth.
    sim.i2c_dev[0].regs[0x00] = 0xF1;
    sim.i2c_dev[0].regs[0x0F] = 0x11;
    sim.i2c_dev[1].regs[0x00] = 0x27;
}

void sr08_display_write(const uint8_t seg[5]) { memcpy(sim.seg, seg, 5); }
void sr08_display_power(bool on)              { sim.power = on; }
void sr08_icons_write(bool fault, bool done) { sim.fault = fault; sim.done = done; }

void sr08_display_read(uint8_t out_seg[5])    { memcpy(out_seg, sim.seg, 5); }
void sr08_icons_read(bool *out_fault, bool *out_done)
{
    *out_fault = sim.fault;
    *out_done = sim.done;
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

// -- i2c: a fake register-convention bus. The first written byte sets
// the device's register pointer; further writes and all reads
// auto-increment (uint8_t ptr wraps at 256, like the real parts).
static int i2c_dev_index(uint8_t addr)
{
    if (addr == 0x18) return 0;
    if (addr == 0x44) return 1;
    return -1;
}

sr08_i2c_status_t sr08_i2c_xfer(uint8_t addr, const uint8_t *w, uint8_t wlen,
                                uint8_t *r, uint8_t rlen)
{
    if (wlen > 32 || rlen > 32) return SR08_I2C_ERR;
    if (sim.i2c_wedge) return SR08_I2C_ERR;
    int d = i2c_dev_index(addr);
    if (d < 0) return SR08_I2C_NACK;
    for (uint8_t i = 0; i < wlen; i++) {
        if (i == 0) sim.i2c_dev[d].ptr = w[0];
        else        sim.i2c_dev[d].regs[sim.i2c_dev[d].ptr++] = w[i];
    }
    for (uint8_t i = 0; i < rlen; i++) {
        // The accel's bank-refresh quirk, verified on-finger 2026-07-18
        // (hardware-reference §8): OUT 0x28..0x2D updates ONLY when a
        // read touches 0x28. Seeds land in a shadow until then, so a
        // script reading an axis pair in isolation pins — on the sim
        // exactly as on the ring.
        if (d == 0 && sim.i2c_dev[d].ptr == 0x28)
            memcpy(&sim.i2c_dev[0].regs[0x28], sim.accel_shadow, 6);
        r[i] = sim.i2c_dev[d].regs[sim.i2c_dev[d].ptr++];
    }
    return SR08_I2C_OK;
}

bool sr08_i2c_recover(void)
{
    if (sim.i2c_wedge == 2) return false;   // hard wedge: recovery fails too
    sim.i2c_wedge = 0;
    return true;
}

bool sr08_p30_read(void) { return sim.p30; }

// -- BLE HID emit: the sim wire. Capture is supervisor-side truth
// (sup_hid records last/count), so this only models completion timing:
// instant unless the wire is held (Task 4's backpressure drill).
bool sr08_hid_emit(uint8_t slot, uint8_t a, uint8_t b)
{
    (void)slot; (void)a; (void)b;      // capture is supervisor-side truth
    if (sim.ble_txhold) sim.ble_held++;
    else                sup_hid_tx_done();   // wire completes instantly
    return true;
}

void sim_ble_txhold(bool hold)
{
    sim.ble_txhold = hold;
    if (!hold) {
        while (sim.ble_held > 0) { sup_hid_tx_done(); sim.ble_held--; }
    }
}

void sr08_pair_window_set(bool open) { sim.pair_window = open; }

// -- 9.5 trapdoor. present() latches the advertised identity (immediate on
// the sim). disconnect() is the supervisor reclaiming the single slot; it
// collapses the target's async drop to a synchronous ladder reset (the
// host is gone -> ladder 0), and counts for the pipe suite's observability.
void sr08_ble_hid_present(bool on) { sim.ble_hid_present = on; }

void sr08_ble_disconnect(void)
{
    sim.ble_disconnects++;
    sup_hid_ladder_set(0);   // the host is gone (target: via the disconnect handler)
}

unsigned sim_ble_disconnects(void) { return sim.ble_disconnects; }
bool     sim_ble_hid_present(void) { return sim.ble_hid_present; }

// The sim can't reset the process; record the request so a pipe test can
// prove the carousel boot? path fires.
void     sr08_reboot(void)         { sim.reboots++; }
unsigned sim_reboots(void)         { return sim.reboots; }

void sr08_safeboot_arm(void)    { sim.safeboot_armed = true; }
bool sr08_safeboot_active(void) { return sim.safeboot_active; }

// X0c EXPERIMENT: the sim has no retained band; both are honest no-ops.
void sr08_persist_paint(void) {}
void sr08_persist_probe(char *out, unsigned cap)
{
    snprintf(out, cap, "OK probe (sim: no retained band)");
}
bool sim_safeboot_armed(void)   { return sim.safeboot_armed; }
// The ring's boot latch, modeled: consume the mark into this-boot state.
void sim_boot(void)
{
    sim.safeboot_active = sim.safeboot_armed;
    sim.safeboot_armed  = false;
}

// -- puppet strings -------------------------------------------
void sim_clock_advance(uint32_t ms)  { sim.now_ms += ms; }
void sim_set_battery_mv(uint16_t mv) { sim.battery_mv = mv; }

void sim_i2c_seed(uint8_t addr, uint8_t reg, uint8_t val)
{
    int d = i2c_dev_index(addr);
    if (d < 0) return;
    if (d == 0 && reg >= 0x28 && reg <= 0x2D) {   // OUT bank: quirk shadow
        sim.accel_shadow[reg - 0x28] = val;
        return;
    }
    sim.i2c_dev[d].regs[reg] = val;
}
void sim_i2c_wedge(int mode) { sim.i2c_wedge = mode; }
void sim_p30_set(bool level) { sim.p30 = level; }
