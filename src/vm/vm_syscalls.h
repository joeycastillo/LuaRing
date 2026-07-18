// vm_syscalls.h — the internal seam between the interpreter (vm.c) and
// the script API binding (vm_syscalls.c). Primitive types only: vm.c
// includes this, and only vm_syscalls.c includes sr08_script_api.h, so
// the interpreter is bound to nothing but bytes and ints.
#ifndef SR08_VM_SYSCALLS_H
#define SR08_VM_SYSCALLS_H

#include <stdbool.h>
#include <stdint.h>

void     vm_sys_show(const char *s);           // NUL-terminated
void     vm_sys_power(bool on);
int32_t  vm_sys_time_field(uint8_t sys_index); // RBC_SYS_HOUR..RBC_SYS_DAY
uint32_t vm_sys_millis(void);
int32_t  vm_sys_battery(void);
int32_t  vm_sys_poll_gesture(void);            // 0 none / 1 tap / 2 long-tap
bool     vm_sys_text_ready(void);
uint16_t vm_sys_get_text(char *buf, uint16_t cap);  // returns strlen(buf)
int32_t  vm_sys_i2c_read(uint8_t addr, uint8_t reg);   // -1 = bus condition
bool     vm_sys_i2c_write(uint8_t addr, uint8_t reg, uint8_t val);
bool     vm_sys_p30(void);
bool     vm_sys_hid(uint8_t slot, uint8_t a, uint8_t b);  // false = not ready
int32_t  vm_sys_ble(void);                                // ladder 0..3
int32_t  vm_sys_ble_event(void);                          // -1 none, else ladder entered

#endif
