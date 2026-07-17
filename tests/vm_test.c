// vm_test.c — direct C harness for the VM: hand-built blobs, exact asserts.
// Grows with the VM through Group B; exits nonzero on any failure.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "vm/vm.h"
#include "vm/rbc.h"

// ---------------------------------------------------------------- helpers

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

// Hand-assemble a blob: header + const pool + code, CRC filled in.
// pool is the already-serialized constant pool (NULL/0 for none).
static size_t build(uint8_t *out, const uint8_t *code, uint16_t code_len,
                    uint16_t globals, uint16_t maxstack,
                    const uint8_t *pool, size_t pool_len, uint16_t const_count)
{
    memcpy(out, RBC_MAGIC, 4);
    out[4] = RBC_VERSION;
    out[5] = 0;
    put16(out + 6, globals);
    put16(out + 8, maxstack);
    put16(out + 10, code_len);
    put16(out + 12, const_count);
    if (pool_len) memcpy(out + RBC_HEADER_SIZE, pool, pool_len);
    memcpy(out + RBC_HEADER_SIZE + pool_len, code, code_len);
    size_t total = RBC_HEADER_SIZE + pool_len + code_len;
    put32(out + 14, rbc_crc32(out + RBC_HEADER_SIZE, total - RBC_HEADER_SIZE));
    return total;
}

// ---------------------------------------------------------------- loader

static void test_loader(void)
{
    vm_t vm;
    const char *err;

    // Bad magic -> rejected.
    uint8_t junk[32] = {0};
    err = NULL;
    assert(!vm_load(&vm, junk, sizeof junk, &err) && err);

    // Too short for a header -> rejected.
    err = NULL;
    assert(!vm_load(&vm, junk, 8, &err) && err);

    // A minimal valid blob (HALT, no consts) -> loads clean.
    uint8_t blob[64];
    uint8_t halt[] = { OP_HALT };
    size_t n = build(blob, halt, sizeof halt, 0, 4, NULL, 0, 0);
    err = NULL;
    assert(vm_load(&vm, blob, n, &err) && !err);

    // Same blob, one code byte corrupted -> CRC rejects it.
    blob[n - 1] ^= 0xFF;
    err = NULL;
    assert(!vm_load(&vm, blob, n, &err) && err);
    blob[n - 1] ^= 0xFF;

    // Wrong version -> rejected (CRC is fine: version sits outside it,
    // so this exercises the version check, not the CRC).
    blob[4] = RBC_VERSION + 1;
    err = NULL;
    assert(!vm_load(&vm, blob, n, &err) && err);
    blob[4] = RBC_VERSION;

    // globals_count over the arena cap -> rejected.
    n = build(blob, halt, sizeof halt, VM_GLOBALS_MAX + 1, 4, NULL, 0, 0);
    err = NULL;
    assert(!vm_load(&vm, blob, n, &err) && err);

    // max_stack_depth over the arena cap -> rejected.
    n = build(blob, halt, sizeof halt, 0, VM_STACK_MAX + 1, NULL, 0, 0);
    err = NULL;
    assert(!vm_load(&vm, blob, n, &err) && err);

    // A const pool that overruns its region -> rejected.
    uint8_t badpool[] = { RBC_CONST_STR, 0xFF, 0xFF };  // claims 65535 bytes
    n = build(blob, halt, sizeof halt, 0, 4, badpool, sizeof badpool, 1);
    err = NULL;
    assert(!vm_load(&vm, blob, n, &err) && err);

    printf("vm_test: loader accepts good blobs, rejects magic/CRC/version/caps/pool\n");
}

int main(void)
{
    test_loader();
    printf("vm_test: all green\n");
    return 0;
}
