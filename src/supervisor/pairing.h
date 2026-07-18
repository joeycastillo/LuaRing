// pairing.h — the B7 ceremony: a bounded pairable window + the passkey
// display. Portable state; the stack-side accept/reject gate is the
// host's (sr08_pair_window_set). Trust never has a script surface.
#ifndef SR08_SUP_PAIRING_H
#define SR08_SUP_PAIRING_H

#include <stdbool.h>
#include <stdint.h>

void sup_pair_init(void);
void sup_pair_open(void);                    // open/re-arm the window
bool sup_pair_tick(uint32_t now_ms);         // true = window just closed
bool sup_pair_active(void);
void sup_pair_passkey(uint32_t key);         // host feed, 0..999999
void sup_pair_done(void);                    // bond concluded: close now
bool sup_pair_render(uint32_t now_ms, char out[6]);  // true = owns the text

#endif
