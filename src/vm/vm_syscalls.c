// vm_syscalls.c — the ONE file in the VM that includes the script API.
// Pure bridging: every function maps a builtin to its script_* call and
// nothing else. Which backend answers (sim or ring supervisor) is the
// linker's business.
#include <string.h>

#include "api/sr08_script_api.h"
#include "vm/rbc.h"
#include "vm/vm_syscalls.h"

void vm_sys_show(const char *s) { script_show_text(s); }
void vm_sys_power(bool on)      { script_display_power(on); }

int32_t vm_sys_time_field(uint8_t sys_index)
{
    script_datetime_t dt;
    script_now(&dt);
    switch (sys_index) {
    case RBC_SYS_HOUR:   return dt.hour;
    case RBC_SYS_MINUTE: return dt.minute;
    case RBC_SYS_SECOND: return dt.second;
    case RBC_SYS_YEAR:   return dt.year;
    case RBC_SYS_MONTH:  return dt.month;
    default:             return dt.day;
    }
}

uint32_t vm_sys_millis(void)  { return script_millis(); }
int32_t  vm_sys_battery(void) { return script_battery_mv(); }

int32_t vm_sys_poll_gesture(void)
{
    script_gesture_t g;
    if (!script_poll_gesture(&g)) return 0;
    return (g == SCRIPT_GESTURE_LONG_TAP) ? 2 : 1;
}

bool vm_sys_text_ready(void) { return script_text_updated(); }

uint16_t vm_sys_get_text(char *buf, uint16_t cap)
{
    script_get_text(buf, cap);
    return (uint16_t)strlen(buf);
}

int32_t vm_sys_i2c_read(uint8_t addr, uint8_t reg) { return script_i2c_read(addr, reg); }

bool vm_sys_i2c_write(uint8_t addr, uint8_t reg, uint8_t val)
{
    return script_i2c_write(addr, reg, val);
}

bool vm_sys_p30(void) { return script_p30(); }

bool vm_sys_hid(uint8_t slot, uint8_t a, uint8_t b) { return script_hid(slot, a, b); }

int32_t vm_sys_ble(void) { return script_ble(); }

int32_t vm_sys_ble_event(void) { return script_ble_event(); }
