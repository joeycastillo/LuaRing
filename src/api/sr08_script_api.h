// sr08_script_api.h — guest <-> supervisor. v3 (ble arc; v2 i2c arc).
// The guest's entire world. Self-contained by design: no HAL types,
// no supervisor internals. This is what the Phase-5 compiler targets.
#ifndef SR08_SCRIPT_API_H
#define SR08_SCRIPT_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// -- The guest provides; the supervisor calls -----------------
void     guest_init(void);
uint32_t guest_step(void);   // max ms until next step; events wake early
#define GUEST_WAKE_ON_EVENT 0xFFFFFFFFu   // "only wake me for events"

// -- Display --------------------------------------------------
void script_show_text(const char *s);  // ASCII->7seg; <=5 chars, longer
                                       // truncates to the window (3b);
                                       // unchanged string is a no-op (P3a-12)
void script_display_power(bool on);    // P3a-1: sleep never touches this

// -- Time -----------------------------------------------------
typedef struct {
    uint16_t year;
    uint8_t  month, day, hour, minute, second;
} script_datetime_t;
void     script_now(script_datetime_t *out);
uint32_t script_millis(void);          // monotonic, for relative timing

// -- Battery --------------------------------------------------
uint16_t script_battery_mv(void);      // cached; never blocks; 0 until first read

// -- Input ----------------------------------------------------
typedef enum { SCRIPT_GESTURE_TAP, SCRIPT_GESTURE_LONG_TAP } script_gesture_t;
bool script_poll_gesture(script_gesture_t *out);   // poll-and-clear

// -- Pushed text ----------------------------------------------
bool script_text_updated(void);              // poll-and-clear
void script_get_text(char *buf, size_t cap); // latest push; "" if none

// -- I2C: the raw bus, mediated (spec S1-S4). Bus conditions are ------
// values, never traps: -1/false covers NACK, timeout, and unrecovered
// bus errors alike. Argument ranges are enforced BELOW this contract
// (the VM traps out-of-range args before these are called).
int32_t script_i2c_read(uint8_t addr, uint8_t reg);              // 0..255, or -1
bool    script_i2c_write(uint8_t addr, uint8_t reg, uint8_t val);
bool    script_p30(void);   // raw P3_0 level (idle-low per hardware-ref §8)

// -- BLE (arc B2/B3): one emit, one ladder. Backpressure is a VALUE. --
bool    script_hid(uint8_t slot, uint8_t a, uint8_t b);  // false = not ready
int32_t script_ble(void);                                // 0..3 (B3 ladder)
int32_t script_ble_event(void);                          // -1 none, else 0..3 just entered

#endif
