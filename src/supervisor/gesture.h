#ifndef SR08_GESTURE_H
#define SR08_GESTURE_H

#include <stdbool.h>
#include <stdint.h>

#include "hal/sr08_hal.h"

typedef enum { SR08_GESTURE_TAP, SR08_GESTURE_LONG_TAP } sr08_gesture_t;

void gesture_init(void);
void gesture_feed(const sr08_touch_event_t *e);   // edges in
void gesture_step(uint32_t now_ms);               // time-based firing
bool gesture_poll(sr08_gesture_t *out);           // gestures out, poll-and-clear
bool gesture_held(void);                          // is a finger on the pad now?
bool gesture_abort_pending(void);                 // D17 hold; poll-and-clear, supervisor-only

#endif
