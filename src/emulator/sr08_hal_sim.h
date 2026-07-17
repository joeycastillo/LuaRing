// sr08_hal_sim.h — puppet strings. ONLY src/emulator/ may include this.
// Exactly the two things only a driver may do: time and physics.
#ifndef SR08_HAL_SIM_H
#define SR08_HAL_SIM_H

#include <stdint.h>

void sim_clock_advance(uint32_t ms);
void sim_set_battery_mv(uint16_t mv);

#endif
