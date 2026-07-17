// sr08_hal.h — supervisor <-> hardware. v0 (Phase 2).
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

#endif
