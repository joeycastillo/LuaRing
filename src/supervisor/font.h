#ifndef SR08_FONT_H
#define SR08_FONT_H

#include <stdint.h>

#define SR08_SEG_BLANK 0x00u

// Hex glyphs 0-F in hardware-reference §3.1 bit order.
// Index 11 ('b') is 0x7A — ATC's table has 0x3A, which renders 'h'.
extern const uint8_t SR08_FONT_HEX[16];

#endif
