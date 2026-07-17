#include <string.h>

#include "supervisor/loader.h"
#include "vm/rbc.h"   // rbc_crc32

static uint8_t  staging[LOADER_MAX];
static uint32_t declared;   // total from begin(); 0 = no push in flight
static uint32_t filled;

bool loader_begin(uint32_t total)
{
    if (total == 0 || total > LOADER_MAX) return false;
    declared = total;
    filled = 0;
    return true;
}

bool loader_chunk(const uint8_t *bytes, size_t n)
{
    if (declared == 0) return false;            // no begin
    if (n > declared - filled) { declared = 0; return false; }
    memcpy(staging + filled, bytes, n);
    filled += (uint32_t)n;
    return true;
}

bool loader_end(uint32_t crc, const uint8_t **blob, size_t *len)
{
    if (declared == 0 || filled != declared) { declared = 0; return false; }
    if (rbc_crc32(staging, filled) != crc)   { declared = 0; return false; }
    *blob = staging;
    *len = filled;
    declared = 0;   // the push is complete; the bytes stay for the VM
    return true;
}

