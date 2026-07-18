// vm_stub_api.c — a canned sr08_script_api backend for the VM test
// harness. Records show() calls, answers time/battery with fixed values;
// the VM under test can't tell it from a real backend.
#include <string.h>

#include "api/sr08_script_api.h"

char     stub_shown[32];
int      stub_show_count;
bool     stub_power;
uint32_t stub_millis;
int      stub_gesture;        // -1 none, else script_gesture_t
bool     stub_text_ready;
char     stub_text[32];

void script_show_text(const char *s)
{
    strncpy(stub_shown, s, sizeof stub_shown - 1);
    stub_shown[sizeof stub_shown - 1] = '\0';
    stub_show_count++;
}

void script_display_power(bool on) { stub_power = on; }

void script_now(script_datetime_t *out)
{
    out->year = 2026; out->month = 7; out->day = 17;
    out->hour = 12; out->minute = 34; out->second = 56;
}

uint32_t script_millis(void)     { return stub_millis; }
uint16_t script_battery_mv(void) { return 4012; }

bool script_poll_gesture(script_gesture_t *out)
{
    if (stub_gesture < 0) return false;
    *out = (script_gesture_t)stub_gesture;
    stub_gesture = -1;
    return true;
}

bool script_text_updated(void)
{
    bool was = stub_text_ready;
    stub_text_ready = false;
    return was;
}

void script_get_text(char *buf, size_t cap)
{
    strncpy(buf, stub_text, cap - 1);
    buf[cap - 1] = '\0';
}

int32_t stub_i2c_result = 0x11;
bool    stub_i2c_write_ok = true;
uint8_t stub_i2c_addr, stub_i2c_reg, stub_i2c_val;
bool    stub_p30;

int32_t script_i2c_read(uint8_t addr, uint8_t reg)
{
    stub_i2c_addr = addr;
    stub_i2c_reg = reg;
    return stub_i2c_result;
}

bool script_i2c_write(uint8_t addr, uint8_t reg, uint8_t val)
{
    stub_i2c_addr = addr;
    stub_i2c_reg = reg;
    stub_i2c_val = val;
    return stub_i2c_write_ok;
}

bool script_p30(void) { return stub_p30; }

bool    stub_hid_ok = true;
uint8_t stub_hid_slot, stub_hid_a, stub_hid_b;
int     stub_hid_calls;
int32_t stub_ble = 3;

bool script_hid(uint8_t slot, uint8_t a, uint8_t b)
{
    stub_hid_slot = slot; stub_hid_a = a; stub_hid_b = b;
    stub_hid_calls++;
    return stub_hid_ok;
}

int32_t script_ble(void) { return stub_ble; }

int32_t stub_ble_event = -1;
int32_t script_ble_event(void) { return stub_ble_event; }
