#ifndef SR08_RENDER_H
#define SR08_RENDER_H

#include <stdbool.h>

void render_init(bool force_on, bool force_off);  // --art / --no-art
void render_update(void);                          // draw iff visible state changed

#endif
