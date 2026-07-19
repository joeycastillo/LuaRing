// sr08_hal_sim.h — puppet strings. ONLY src/emulator/ may include this.
// Exactly the two things only a driver may do: time and physics.
#ifndef SR08_HAL_SIM_H
#define SR08_HAL_SIM_H

#include <stdbool.h>
#include <stdint.h>

void sim_clock_advance(uint32_t ms);
void sim_set_battery_mv(uint16_t mv);
void sim_i2c_seed(uint8_t addr, uint8_t reg, uint8_t val);
void sim_i2c_wedge(int mode);      // 0 off, 1 soft, 2 hard
void sim_p30_set(bool level);
void sim_ble_txhold(bool hold);   // hold completions; release flushes (Task 4)
unsigned sim_ble_disconnects(void);   // 9.5: count of supervisor-issued slot reclaims
bool     sim_ble_hid_present(void);   // Task 10: is the advertised identity HID?
unsigned sim_reboots(void);           // carousel boot? request count
bool     sim_safeboot_armed(void);    // A5: is the retained-RAM SAFE mark set?
void     sim_boot(void);              // model the ring's boot latch: consume the mark

#endif
