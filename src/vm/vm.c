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
    if (pool_len > 0x7FFF)                { *err = "const pool too large";     return false; }  // str-ref offset is 15 bits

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

    // Mount: read-only views in, whole arena reset (all-zero = all-NIL:
    // no slot ever exposes indeterminate memory to the guest).
    memset(vm->globals, 0, sizeof vm->globals);
    memset(vm->stack,   0, sizeof vm->stack);
    memset(vm->frames,  0, sizeof vm->frames);
    memset(vm->scratch, 0, sizeof vm->scratch);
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

// ---------------------------------------------------------------- values

typedef vm_value_t value_t;

static value_t mk_nil(void)         { value_t v = { VM_VAL_NIL, 0 };  return v; }
static value_t mk_bool(bool b)      { value_t v = { VM_VAL_BOOL, b ? 1u : 0u }; return v; }
static value_t mk_int(int32_t i)    { value_t v = { VM_VAL_INT, (uint32_t)i }; return v; }

static bool truthy(value_t v)       // Lua: nil/false falsy; 0 and "" truthy
{
    return !(v.tag == VM_VAL_NIL || (v.tag == VM_VAL_BOOL && v.u == 0));
}

// String references: u = (region:1 | offset:15 | len:16). Resolve with a
// fresh bounds check on every deref — the packed bits are guest-reachable
// state and get no benefit of the doubt.
#define STR_REGION(u) ((u) >> 31)
#define STR_OFF(u)    (((u) >> 16) & 0x7FFFu)
#define STR_LEN(u)    ((u) & 0xFFFFu)

static bool str_bytes(const vm_t *vm, uint32_t u, const uint8_t **p, uint16_t *len)
{
    uint32_t off = STR_OFF(u), n = STR_LEN(u);
    if (STR_REGION(u) == 0) {
        if (off + n > vm->pool_len) return false;
        *p = vm->pool + off;
    } else {
        if (off + n > (uint32_t)VM_SCRATCH) return false;
        *p = vm->scratch + off;
    }
    *len = (uint16_t)n;
    return true;
}

// ---------------------------------------------------------------- traps

// Helpers report failure by setting the fault; the loop notices after the
// op. fault_pc is maintained at the top of each iteration, so a helper
// fault lands on the op that caused it.
static bool trap(vm_t *vm, uint8_t kind)
{
    vm->faulted = true;
    vm->fault_kind = kind;
    return false;
}

static bool fetch8(vm_t *vm, uint8_t *out)
{
    if (vm->pc >= vm->code_len) return trap(vm, VM_TRAP_OPERAND);
    *out = vm->code[vm->pc++];
    return true;
}

static bool fetch16(vm_t *vm, uint16_t *out)
{
    if ((uint32_t)vm->pc + 2 > vm->code_len) return trap(vm, VM_TRAP_OPERAND);
    *out = (uint16_t)(vm->code[vm->pc] | (vm->code[vm->pc + 1] << 8));
    vm->pc = (uint16_t)(vm->pc + 2);
    return true;
}

static bool push(vm_t *vm, value_t v)
{
    if (vm->sp >= vm->max_stack) return trap(vm, VM_TRAP_STACK);
    vm->stack[vm->sp++] = v;
    return true;
}

static uint8_t stack_floor(const vm_t *vm)
{
    return vm->fp ? vm->frames[vm->fp - 1].base_sp : 0;
}

static bool pop(vm_t *vm, value_t *out)
{
    if (vm->sp <= stack_floor(vm)) return trap(vm, VM_TRAP_STACK);
    *out = vm->stack[--vm->sp];
    return true;
}

static bool pop_int(vm_t *vm, int32_t *out)
{
    value_t v;
    if (!pop(vm, &v)) return false;
    if (v.tag != VM_VAL_INT) return trap(vm, VM_TRAP_TYPE);
    *out = (int32_t)v.u;
    return true;
}

// ---------------------------------------------------------------- arithmetic

// All arithmetic wraps via unsigned math: signed overflow is UB in C (and
// a sanitizer trip in the emulator), and Lua integers wrap anyway.
static int32_t wrap_add(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
static int32_t wrap_sub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
static int32_t wrap_mul(int32_t a, int32_t b) { return (int32_t)((uint32_t)a * (uint32_t)b); }

static int32_t floordiv(int32_t a, int32_t b)  // b != 0; Lua //
{
    if (b == -1) return (int32_t)(0u - (uint32_t)a);  // INT_MIN/-1 would be UB
    int32_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}

static int32_t floormod(int32_t a, int32_t b)  // b != 0; result takes b's sign
{
    if (b == -1) return 0;
    int32_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) r += b;
    return r;
}

static bool eq_values(const vm_t *vm, value_t a, value_t b, bool *out)
{
    if (a.tag != b.tag) { *out = false; return true; }
    switch (a.tag) {
    case VM_VAL_NIL:  *out = true; return true;
    case VM_VAL_BOOL:
    case VM_VAL_INT:  *out = (a.u == b.u); return true;
    default: {        // VM_VAL_STR: content, not identity
        const uint8_t *pa, *pb;
        uint16_t la, lb;
        if (!str_bytes(vm, a.u, &pa, &la) || !str_bytes(vm, b.u, &pb, &lb))
            return false;
        *out = (la == lb) && (memcmp(pa, pb, la) == 0);
        return true;
    }
    }
}

// ---------------------------------------------------------------- run

uint32_t vm_fault_pc(const vm_t *vm)   { return vm->fault_pc; }
int      vm_fault_kind(const vm_t *vm) { return vm->fault_kind; }

#define TRAP(k) do { vm->faulted = true; vm->fault_kind = (k); return VM_FAULT; } while (0)

vm_result_t vm_run(vm_t *vm, unsigned budget, uint32_t now_ms, uint32_t *out_wake_ms)
{
    (void)now_ms; (void)out_wake_ms;
    if (vm->faulted) return VM_FAULT;   // a faulted machine stays faulted

    while (budget--) {
        vm->fault_pc = vm->pc;          // the op about to execute
        if (vm->pc >= vm->code_len) TRAP(VM_TRAP_PC);
        uint8_t op = vm->code[vm->pc++];
        switch (op) {

        case OP_PUSH_I8: {
            uint8_t raw;
            if (fetch8(vm, &raw)) push(vm, mk_int((int8_t)raw));
            break;
        }
        case OP_PUSH_CONST: {
            uint16_t idx;
            if (!fetch16(vm, &idx)) break;
            if (idx >= vm->const_count) { trap(vm, VM_TRAP_CONST); break; }
            uint16_t off = vm->const_off[idx];   // load-validated entry start
            if (vm->pool[off] == RBC_CONST_INT) {
                push(vm, mk_int((int32_t)rd32(vm->pool + off + 1)));
            } else {
                uint16_t slen = rd16(vm->pool + off + 1);
                value_t v = { VM_VAL_STR,
                              ((uint32_t)(off + 3) << 16) | slen };  // region 0
                push(vm, v);
            }
            break;
        }
        case OP_PUSH_NIL:   push(vm, mk_nil());        break;
        case OP_PUSH_TRUE:  push(vm, mk_bool(true));   break;
        case OP_PUSH_FALSE: push(vm, mk_bool(false));  break;
        case OP_POP: {
            value_t v;
            pop(vm, &v);
            break;
        }
        case OP_DUP: {
            if (vm->sp == 0) { trap(vm, VM_TRAP_STACK); break; }
            push(vm, vm->stack[vm->sp - 1]);
            break;
        }

        case OP_LOAD_GLOBAL: {
            uint16_t slot;
            if (!fetch16(vm, &slot)) break;
            if (slot >= vm->globals_count) { trap(vm, VM_TRAP_GLOBAL); break; }
            push(vm, vm->globals[slot]);
            break;
        }
        case OP_STORE_GLOBAL: {
            uint16_t slot;
            value_t v;
            if (!fetch16(vm, &slot)) break;
            if (slot >= vm->globals_count) { trap(vm, VM_TRAP_GLOBAL); break; }
            if (pop(vm, &v)) vm->globals[slot] = v;
            break;
        }

        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: {
            int32_t a, b;
            if (!pop_int(vm, &b) || !pop_int(vm, &a)) break;
            if ((op == OP_DIV || op == OP_MOD) && b == 0) { trap(vm, VM_TRAP_DIV0); break; }
            int32_t r = 0;
            switch (op) {
            case OP_ADD: r = wrap_add(a, b); break;
            case OP_SUB: r = wrap_sub(a, b); break;
            case OP_MUL: r = wrap_mul(a, b); break;
            case OP_DIV: r = floordiv(a, b); break;
            default:     r = floormod(a, b); break;
            }
            push(vm, mk_int(r));
            break;
        }

        case OP_EQ: case OP_NE: {
            value_t a, b;
            bool eq;
            if (!pop(vm, &b) || !pop(vm, &a)) break;
            if (!eq_values(vm, a, b, &eq)) { trap(vm, VM_TRAP_TYPE); break; }
            push(vm, mk_bool(op == OP_EQ ? eq : !eq));
            break;
        }
        case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
            int32_t a, b;
            bool r;
            if (!pop_int(vm, &b) || !pop_int(vm, &a)) break;
            switch (op) {
            case OP_LT: r = a < b;  break;
            case OP_LE: r = a <= b; break;
            case OP_GT: r = a > b;  break;
            default:    r = a >= b; break;
            }
            push(vm, mk_bool(r));
            break;
        }
        case OP_NOT: {
            value_t v;
            if (pop(vm, &v)) push(vm, mk_bool(!truthy(v)));
            break;
        }

        case OP_LOAD_LOCAL: {
            uint8_t slot;
            if (!fetch8(vm, &slot)) break;
            if (vm->fp == 0 || slot >= VM_LOCALS_MAX) { trap(vm, VM_TRAP_LOCAL); break; }
            push(vm, vm->frames[vm->fp - 1].locals[slot]);
            break;
        }
        case OP_STORE_LOCAL: {
            uint8_t slot;
            value_t v;
            if (!fetch8(vm, &slot)) break;
            if (vm->fp == 0 || slot >= VM_LOCALS_MAX) { trap(vm, VM_TRAP_LOCAL); break; }
            if (pop(vm, &v)) vm->frames[vm->fp - 1].locals[slot] = v;
            break;
        }

        case OP_CALL_FN: {
            uint16_t target;
            uint8_t argc;
            if (!fetch16(vm, &target) || !fetch8(vm, &argc)) break;
            if (target >= vm->code_len) { trap(vm, VM_TRAP_PC); break; }
            if (vm->fp >= VM_FRAMES_MAX || argc > VM_LOCALS_MAX)
                { trap(vm, VM_TRAP_CALLDEPTH); break; }
            vm_frame_t *f = &vm->frames[vm->fp];
            memset(f->locals, 0, sizeof f->locals);   // unset locals read as nil
            bool ok = true;
            for (uint8_t i = argc; i-- > 0; )         // args popped into locals 0..argc-1
                if (!pop(vm, &f->locals[i])) { ok = false; break; }
            if (!ok) break;
            f->ret_pc  = vm->pc;
            f->base_sp = vm->sp;
            vm->fp++;
            vm->pc = target;
            break;
        }
        case OP_RET: {
            // Return value = top of this frame's stack, nil if it left none.
            value_t v = mk_nil();
            if (vm->sp > stack_floor(vm)) v = vm->stack[vm->sp - 1];
            if (vm->fp == 0) return VM_EXITED;        // top-level return
            vm_frame_t *f = &vm->frames[--vm->fp];
            vm->sp = f->base_sp;
            vm->pc = f->ret_pc;
            push(vm, v);
            break;
        }

        case OP_JMP: {
            uint16_t t;
            if (!fetch16(vm, &t)) break;
            if (t >= vm->code_len) { trap(vm, VM_TRAP_PC); break; }
            vm->pc = t;
            break;
        }
        case OP_JMP_IF_FALSE: {
            uint16_t t;
            value_t v;
            if (!fetch16(vm, &t)) break;
            if (!pop(vm, &v)) break;
            if (!truthy(v)) {
                if (t >= vm->code_len) { trap(vm, VM_TRAP_PC); break; }
                vm->pc = t;
            }
            break;
        }

        case OP_HALT:
            return VM_EXITED;

        default:
            TRAP(VM_TRAP_BADOP);   // CALL_FN/RET (B3), SYSCALL/CONCAT (B4)
        }
        if (vm->faulted) return VM_FAULT;
    }
    return VM_SLICE;
}
