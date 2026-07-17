// loader.h — RAM staging for pushed bytecode (Phase 5, volatile regime).
// Chunks accumulate into a static buffer; end() checks fill + CRC and
// hands out the staged blob. The buffer owns the bytes for as long as
// the VM guest runs them — restage only when the VM is not the guest.
#ifndef SR08_LOADER_H
#define SR08_LOADER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LOADER_MAX 2048u

bool loader_begin(uint32_t total);                     // total <= LOADER_MAX
bool loader_chunk(const uint8_t *bytes, size_t n);     // false past total
// CRC (rbc_crc32) over the full staged blob must match; on success points
// *blob at the staging buffer.
bool loader_end(uint32_t crc, const uint8_t **blob, size_t *len);

#endif
