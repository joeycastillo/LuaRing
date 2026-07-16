#ifndef SR08_CLOCK_H
#define SR08_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

#include "api/sr08_script_api.h"   // script_datetime_t

void clock_init(void);   // 2026-01-01 00:00:00 until set
bool clock_set(uint16_t y, uint8_t mo, uint8_t d,
               uint8_t h, uint8_t mi, uint8_t s);   // full calendar validation
void clock_now(script_datetime_t *out);

#endif
