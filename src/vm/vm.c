// vm.c — the interpreter: loader, arena, dispatch, sandbox checks.
// Bytecode arrives over BLE and is UNTRUSTED: every index, offset, jump
// target, and stack move is checked at execution; the compiler is trusted
// for nothing. A bad blob traps (VM_FAULT) — it never escapes the arena.
#include <string.h>

#include "vm/vm.h"
#include "vm/rbc.h"

// ---------------------------------------------------------------- crc32

uint32_t rbc_crc32(const uint8_t *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return crc ^ 0xFFFFFFFFu;
}

// ---------------------------------------------------------------- loader

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool vm_load(vm_t *vm, const uint8_t *blob, size_t len, const char **err)
{
    if (len < RBC_HEADER_SIZE)            { *err = "blob shorter than header"; return false; }
    if (memcmp(blob, RBC_MAGIC, 4) != 0)  { *err = "bad magic";                return false; }
    if (blob[RBC_OFF_VERSION] != RBC_VERSION) { *err = "unsupported version"; return false; }
    if (blob[RBC_OFF_FLAGS] != 0)         { *err = "nonzero flags";            return false; }

    uint16_t globals  = rd16(blob + RBC_OFF_GLOBALS);
    uint16_t maxstk   = rd16(blob + RBC_OFF_MAXSTK);
    uint16_t code_len = rd16(blob + RBC_OFF_CODELEN);
    uint16_t nconst   = rd16(blob + RBC_OFF_NCONST);

    if (globals > VM_GLOBALS_MAX)         { *err = "globals_count over cap";   return false; }
    if (maxstk > VM_STACK_MAX)            { *err = "max_stack_depth over cap"; return false; }
    if (nconst > VM_CONSTS_MAX)           { *err = "const_count over cap";     return false; }
    if (code_len == 0)                    { *err = "empty code";               return false; }
    if (len < (size_t)RBC_HEADER_SIZE + code_len) { *err = "code_len overruns blob"; return false; }

    if (rbc_crc32(blob + RBC_HEADER_SIZE, len - RBC_HEADER_SIZE) != rd32(blob + RBC_OFF_CRC))
        { *err = "CRC mismatch"; return false; }

    // The pool sits between the header and the code; walking it must land
    // exactly on the code boundary (trailing junk = reject).
    size_t pool_len = len - RBC_HEADER_SIZE - code_len;
    const uint8_t *pool = blob + RBC_HEADER_SIZE;
    if (pool_len > 0xFFFF)                { *err = "const pool too large";     return false; }

    size_t off = 0;
    for (uint16_t i = 0; i < nconst; i++) {
        vm->const_off[i] = (uint16_t)off;
        if (off + 1 > pool_len)           { *err = "const pool truncated";     return false; }
        uint8_t tag = pool[off++];
        if (tag == RBC_CONST_INT) {
            if (off + 4 > pool_len)       { *err = "const pool truncated";     return false; }
            off += 4;
        } else if (tag == RBC_CONST_STR) {
            if (off + 2 > pool_len)       { *err = "const pool truncated";     return false; }
            uint16_t slen = rd16(pool + off);
            off += 2;
            if (off + slen > pool_len)    { *err = "const pool truncated";     return false; }
            off += slen;
        } else                            { *err = "bad const tag";            return false; }
    }
    if (off != pool_len)                  { *err = "const pool has trailing bytes"; return false; }

    // Mount: read-only views in, whole arena reset.
    memset(vm->globals, 0, sizeof vm->globals);   // all NIL (tag 0)
    vm->code          = blob + RBC_HEADER_SIZE + pool_len;
    vm->pool          = pool;
    vm->code_len      = code_len;
    vm->pool_len      = (uint16_t)pool_len;
    vm->const_count   = nconst;
    vm->globals_count = globals;
    vm->max_stack     = maxstk;
    vm->pc            = 0;
    vm->sp            = 0;
    vm->fp            = 0;
    vm->scratch_used  = 0;
    vm->faulted       = false;
    vm->fault_kind    = VM_TRAP_NONE;
    vm->fault_pc      = 0;
    return true;
}

// ---------------------------------------------------------------- run

uint32_t vm_fault_pc(const vm_t *vm)   { return vm->fault_pc; }
int      vm_fault_kind(const vm_t *vm) { return vm->fault_kind; }

#define TRAP(k) do { vm->faulted = true; vm->fault_kind = (k); \
                     vm->fault_pc = start_pc; return VM_FAULT; } while (0)

vm_result_t vm_run(vm_t *vm, unsigned budget, uint32_t now_ms, uint32_t *out_wake_ms)
{
    (void)now_ms; (void)out_wake_ms;
    if (vm->faulted) return VM_FAULT;   // a faulted machine stays faulted

    while (budget--) {
        uint16_t start_pc = vm->pc;
        if (vm->pc >= vm->code_len) TRAP(VM_TRAP_PC);
        uint8_t op = vm->code[vm->pc++];
        switch (op) {
        case OP_HALT:
            return VM_EXITED;
        default:
            TRAP(VM_TRAP_BADOP);   // the dispatch grows in B2-B4
        }
    }
    return VM_SLICE;
}
