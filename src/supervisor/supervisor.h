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

// Supervisor status (interim I3): one struct, one writer, one dot. The
// tri-state light makes both-LEDs-lit unrepresentable through this API
// (poke_icons is the debug bypass). set() latches the text, drives the
// icons, and resets the fault line to 0.
typedef enum { SR08_LIGHT_NONE, SR08_LIGHT_OK, SR08_LIGHT_FAULT } sr08_light_t;
void         supervisor_status_set(const char *text, sr08_light_t light);
void         supervisor_status_line_set(uint16_t line);   // fault detail; 0 = none
const char  *supervisor_status_text(void);
sr08_light_t supervisor_status_light(void);
uint16_t     supervisor_status_line(void);

// Stage a complete bytecode blob and mount it as the VM guest (Phase 5).
// Detaches a running VM guest first — never restage under one; the
// staging buffer is its code. Transports: the ring's bytecode
// characteristic, the emulator's push_file harness verb.
bool supervisor_stage_blob(const uint8_t *blob, uint32_t len, const char **err);

#endif
