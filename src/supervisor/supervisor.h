#ifndef SR08_SUPERVISOR_H
#define SR08_SUPERVISOR_H

#include <stdbool.h>
#include <stdint.h>

void supervisor_init(void);
void supervisor_step(void);

// stop/start verbs (D17's BLE half, 3b): stop detaches the guest.
void supervisor_stop(void);
void supervisor_start(void);
bool supervisor_running(void);

// ms until the guest's deadline; 0xFFFFFFFF = none (event-only or stopped).
// The ring host arms a kernel timer from this so sleep still wakes on time.
uint32_t supervisor_ms_to_deadline(void);

#endif
