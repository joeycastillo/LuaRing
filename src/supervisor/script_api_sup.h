// script_api_sup.h — supervisor-side hooks into script_api.c.
// The guest never sees this header.
#ifndef SR08_SCRIPT_API_SUP_H
#define SR08_SCRIPT_API_SUP_H

#include <stdbool.h>
#include <stdint.h>

#include "supervisor/gesture.h"

void sapi_init(void);
void sapi_tick(void);                            // marquee + battery cache
void sapi_forward_gesture(sr08_gesture_t g);     // THE D17 filter point
void sapi_drain_gestures(void);                  // abort/stop: discard staged input
bool sapi_push_text(const char *s);              // text verb; false = too long/empty
void sapi_raise_event(void);                     // e.g. clock changed
bool sapi_take_event(void);                      // scheduler: consume event flag
bool sapi_battery_force(uint16_t *out_mv);       // battery verb; updates cache
void sapi_i2c_quiesce(void);                     // S6: rest the bus devices

#endif
