#include "supervisor/font.h"

const uint8_t SR08_FONT_HEX[16] = {
    0x77, 0x24, 0x5D, 0x6D, 0x2E, 0x6B, 0x7B, 0x25,
    0x7F, 0x6F, 0x3F, 0x7A, 0x53, 0x7C, 0x5B, 0x1B,
};

uint8_t font_glyph(char c)
{
    if (c >= '0' && c <= '9') return SR08_FONT_HEX[c - '0'];
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    switch (c) {
    case 'A': return 0x3F; case 'B': return 0x7A; case 'C': return 0x53;
    case 'D': return 0x7C; case 'E': return 0x5B; case 'F': return 0x1B;
    case 'G': return 0x73; case 'H': return 0x3E; case 'I': return 0x24;
    case 'J': return 0x64; case 'L': return 0x52; case 'N': return 0x38;
    case 'O': return 0x78; case 'P': return 0x1F; case 'Q': return 0x2F;
    case 'R': return 0x18; case 'S': return 0x6B; case 'T': return 0x5A;
    case 'U': return 0x76; case 'V': return 0x70; case 'Y': return 0x6E;
    case 'Z': return 0x5D; case '-': return 0x08;
    default:  return 0x00;   // space, K M W X, everything else
    }
}
