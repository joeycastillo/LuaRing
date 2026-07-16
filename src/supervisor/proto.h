// proto.h — device verbs. Core code: identical over stdin and (at 3b) GATT.
#ifndef SR08_PROTO_H
#define SR08_PROTO_H

#include <stddef.h>

// One device-verb line in, exactly one reply line out (no trailing newline).
void sr08_proto_handle_line(const char *line, char *reply, size_t cap);

#endif
