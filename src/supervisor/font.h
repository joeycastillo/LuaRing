#ifndef SR08_FONT_H
#define SR08_FONT_H

#include <stdint.h>

#define SR08_SEG_BLANK 0x00u

// Hex glyphs 0-F in hardware-reference §3.1 bit order.
// Index 11 ('b') is 0x7A — ATC's table has 0x3A, which renders 'h'.
extern const uint8_t SR08_FONT_HEX[16];

// ASCII -> segments: the gossamer-derived single-case map (interim spec
// §5), covering space through '_'. Lowercase folds up; anything outside
// the range renders blank. O renders as lowercase o, distinct from zero.
uint8_t font_glyph(char c);

#endif
