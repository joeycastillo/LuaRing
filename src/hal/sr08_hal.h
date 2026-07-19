// sr08_hal.h — supervisor <-> hardware. v3 (ble arc; v1 i2c arc; v0 Phase 2).
// Only the supervisor includes this; only sr08_hal_*.c sees vendor headers.
#ifndef SR08_HAL_H
#define SR08_HAL_H

#include <stdbool.h>
#include <stdint.h>

void sr08_hal_init(void);

// -- Display: the five digits. State, not scanning. -----------
// seg[0..4] = digits 1..5 left to right; bit order per
// hardware-reference §3.1: bit0=A, 1=F, 2=B, 3=G, 4=E, 5=C, 6=D.
void sr08_display_write(const uint8_t seg[5]);
void sr08_display_power(bool on);   // gates the whole panel, icons included

// -- Icons: the supervisor's status channel (D5). --------------
// Scripts have no icon access, so a lit icon is unambiguously
// supervisor speech: fault = "I caught your script", done = "it
// finished cleanly". Physically the heart/shoes LEDs; bit
// positions are sr08_hal_ring.c's secret (Phase 0 bit-walk).
void sr08_icons_write(bool fault, bool done);

// -- Read-back: the truth as last written. ---------------------
// Both backends store this anyway (sim struct, ring scan buffer);
// assert_display on a live ring must read the device's truth.
void sr08_display_read(uint8_t out_seg[5]);
void sr08_icons_read(bool *out_fault, bool *out_done);
bool sr08_power_read(void);

// -- Touch: edges only, poll-and-clear. Meaning is made above. -
typedef struct {
    bool     down;    // true = finger-down edge, false = lift
    uint32_t at_ms;   // sr08_now_ms() at the edge
} sr08_touch_event_t;
bool sr08_poll_touch_event(sr08_touch_event_t *out);
void sr08_touch_inject(bool down);  // synthetic edge, same queue the pad feeds

// -- Time: monotonic milliseconds; wraps at ~49.7 days. --------
// Compare by subtraction only: (uint32_t)(now - then) >= interval.
uint32_t sr08_now_ms(void);

// -- Battery: request/complete, never blocks. ------------------
// May take arbitrarily many polls; the sim completes on the first.
void sr08_request_battery_read(void);
bool sr08_battery_read_complete(uint16_t *out_mv);

// -- I2C: one transaction primitive (spec S5). Write wlen bytes, ------
// repeated-start, read rlen bytes; either length may be zero. wlen and
// rlen are capped at 32 — the invariant-2 bound: worst-case bus hold
// ~3 ms at 100 kHz, so the radio never waits longer on one syscall.
// Lengths above the cap are a caller bug -> SR08_I2C_ERR. Three-valued
// status because the supervisor's policy distinguishes a clean NACK
// (normal; scanners probe dead addresses) from a bus error (recover +
// retry once). Scripts only ever see -1/false.
typedef enum { SR08_I2C_OK, SR08_I2C_NACK, SR08_I2C_ERR } sr08_i2c_status_t;
sr08_i2c_status_t sr08_i2c_xfer(uint8_t addr, const uint8_t *w, uint8_t wlen,
                                uint8_t *r, uint8_t rlen);
bool sr08_i2c_recover(void);   // nine clocks + STOP; true if lines idle high after
bool sr08_p30_read(void);      // the mystery wire (hardware-reference §8/§9)

// -- BLE HID port (arc B9): implemented per host. Emit hands one 2-byte
// report to the radio layer; false = the host side can't take it (the
// supervisor's ladder/cap gates sit ABOVE this call). Must never block.
bool sr08_hid_emit(uint8_t slot, uint8_t a, uint8_t b);

// Pairing gate (B7): while open the stack accepts pairing requests;
// bonded-link re-encryption is never gated by this.
void sr08_pair_window_set(bool open);

// -- Reboot (bench guardrail): a full chip reset. Clears the RAM bond
// (retention is re-zeroed on reset) and drops every connection -- the
// clean-slate escape reachable from the shell carousel even when BLE is
// wedged (invariant 3: the touch pad always answers). Never returns on the
// ring; the sim records the request.
void sr08_reboot(void);

// SAFE mode (encrypt-everything amendment A4/A5): arm marks the NEXT
// boot as SAFE (rung 1 — unencrypted full surface, no HID); active
// reports whether THIS boot consumed the mark. The mark lives in
// retained RAM on the ring (dies with power) and is cleared by the boot
// that reads it — SAFE never survives a reboot.
void sr08_safeboot_arm(void);
bool sr08_safeboot_active(void);

// EXPERIMENT (X0c retention probe, 2026-07-19, bench log 20260719-x0):
// map what actually survives a reset in the unclaimed band between
// __bss_end__ and __StackLimit. paint fills the band with a sentinel
// pattern; probe reports what THIS boot found there, captured before
// the breaker strike / safeboot latch rewrite the marks. Sim: honest
// no-ops. Delete with the experiment.
void sr08_persist_paint(void);
void sr08_persist_probe(char *out, unsigned cap);

// -- BLE HID as a mode (trapdoor, 9.5). present() LATCHES the advertised
// identity (console <-> HID keyboard): immediate in the sim; on the ring
// it lands now if advertising, else at the next adv start (9.6).
// disconnect() is the supervisor reclaiming the single slot. Both never
// block.
void sr08_ble_hid_present(bool on);
void sr08_ble_disconnect(void);

#endif
