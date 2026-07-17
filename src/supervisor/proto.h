// proto.h — device verbs. Core code: identical over stdin and (at 3b) GATT.
#ifndef SR08_PROTO_H
#define SR08_PROTO_H

#include <stdbool.h>
#include <stddef.h>

// One device-verb line in, exactly one reply line out (no trailing newline).
void sr08_proto_handle_line(const char *line, char *reply, size_t cap);

// Backend-defined (emulator main / ring host): clear the boot-loop breaker.
// Returns false where no breaker exists (the sim).
bool sr08_platform_breaker_clear(void);

// Backend-defined: the raw slot/tick clock behind sr08_now_ms, for the clk
// diagnostic verb. 0xFFFFFFFF = no raw clock here (sim) or unreadable now
// (ring: BLE core asleep).
#include <stdint.h>
uint32_t sr08_platform_raw_slots(void);

#endif
