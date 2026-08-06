// vm_test.c — direct C harness for the VM: hand-built blobs, exact asserts.
// Grows with the VM through Group B; exits nonzero on any failure.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "vm/vm.h"
#include "vm/rbc.h"
#include "api/sr08_script_api.h"   // GUEST_WAKE_ON_EVENT, gesture values
#include "supervisor/loader.h"
#include "supervisor/vm_guest.h"

// ---------------------------------------------------------------- helpers

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

// Hand-assemble a blob: header + pool + line table + code, CRC filled in.
// pairs is the serialized pc->line table (npairs entries of u16 off,
// u16 line); the count word is mandatory in the format, 0 pairs legal.
static size_t build_lines(uint8_t *out, const uint8_t *code, uint16_t code_len,
                          uint16_t globals, uint16_t maxstack,
                          const uint8_t *pool, size_t pool_len, uint16_t const_count,
                          const uint8_t *pairs, uint16_t npairs)
{
    memcpy(out, RBC_MAGIC, 4);
    out[4] = RBC_VERSION;
    out[5] = 0;
    put16(out + 6, globals);
    put16(out + 8, maxstack);
    put16(out + 10, code_len);
    put16(out + 12, const_count);
    size_t off = RBC_HEADER_SIZE;
    if (pool_len) memcpy(out + off, pool, pool_len);
    off += pool_len;
    put16(out + off, npairs);
    off += 2;
    if (npairs) memcpy(out + off, pairs, (size_t)npairs * 4u);
    off += (size_t)npairs * 4u;
    memcpy(out + off, code, code_len);
    size_t total = off + code_len;
    put32(out + 14, rbc_crc32(out + RBC_HEADER_SIZE, total - RBC_HEADER_SIZE));
    return total;
}

static size_t build(uint8_t *out, const uint8_t *code, uint16_t code_len,
                    uint16_t globals, uint16_t maxstack,
                    const uint8_t *pool, size_t pool_len, uint16_t const_count)
{
    return build_lines(out, code, code_len, globals, maxstack,
                       pool, pool_len, const_count, NULL, 0);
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

// ---------------------------------------------------------------- dispatch

static int32_t g0_int(const vm_t *vm)
{
    assert(vm->globals[0].tag == VM_VAL_INT);
    return (int32_t)vm->globals[0].u;
}

static void test_dispatch(void)
{
    vm_t vm;
    const char *err;
    uint8_t blob[256];
    uint32_t wake;

    // 2 + 3 -> globals[0]; clean exit.
    {
        uint8_t code[] = { OP_PUSH_I8, 2, OP_PUSH_I8, 3, OP_ADD,
                           OP_STORE_GLOBAL, 0, 0, OP_HALT };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 5);
    }

    // Division by zero traps, at the DIV's pc.
    {
        uint8_t code[] = { OP_PUSH_I8, 1, OP_PUSH_I8, 0, OP_DIV, OP_HALT };
        size_t n = build(blob, code, sizeof code, 0, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_FAULT);
        assert(vm_fault_kind(&vm) == VM_TRAP_DIV0 && vm_fault_pc(&vm) == 4);
        // A faulted machine stays faulted.
        assert(vm_run(&vm, 100, 0, &wake) == VM_FAULT);
    }

    // DIV is floor division: -7 // 2 == -4.
    {
        uint8_t code[] = { OP_PUSH_I8, (uint8_t)-7, OP_PUSH_I8, 2, OP_DIV,
                           OP_STORE_GLOBAL, 0, 0, OP_HALT };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == -4);
    }

    // MOD takes the divisor's sign (Lua): -7 % 3 == 2.
    {
        uint8_t code[] = { OP_PUSH_I8, (uint8_t)-7, OP_PUSH_I8, 3, OP_MOD,
                           OP_STORE_GLOBAL, 0, 0, OP_HALT };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 2);
    }

    // Pushing past the header's max_stack_depth traps.
    {
        uint8_t code[] = { OP_PUSH_I8, 1, OP_PUSH_I8, 1, OP_PUSH_I8, 1,
                           OP_PUSH_I8, 1, OP_PUSH_I8, 1, OP_HALT };
        size_t n = build(blob, code, sizeof code, 0, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_FAULT);
        assert(vm_fault_kind(&vm) == VM_TRAP_STACK);
    }

    // A busy loop never escapes the budget: SLICE, and SLICE again on resume.
    {
        uint8_t code[] = { OP_JMP, 0, 0 };
        size_t n = build(blob, code, sizeof code, 0, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_SLICE);
        assert(vm_run(&vm, 100, 0, &wake) == VM_SLICE);
    }

    // if 2 < 3 then g0 = 1 else g0 = 0 end -> 1.
    {
        uint8_t code[] = {
            OP_PUSH_I8, 2,            //  0
            OP_PUSH_I8, 3,            //  2
            OP_LT,                    //  4
            OP_JMP_IF_FALSE, 16, 0,   //  5
            OP_PUSH_I8, 1,            //  8
            OP_STORE_GLOBAL, 0, 0,    // 10
            OP_JMP, 21, 0,            // 13
            OP_PUSH_I8, 0,            // 16
            OP_STORE_GLOBAL, 0, 0,    // 18
            OP_HALT,                  // 21
        };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 1);
    }

    // Lua truthiness: 0 is truthy, so the branch is NOT taken.
    {
        uint8_t code[] = {
            OP_PUSH_I8, 0,            //  0
            OP_JMP_IF_FALSE, 10, 0,   //  2
            OP_PUSH_I8, 1,            //  5
            OP_STORE_GLOBAL, 0, 0,    //  7
            OP_HALT,                  // 10
        };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 1);
    }

    // NOT nil -> true; EQ of two same-content string consts -> true (content,
    // not identity). Pool: INT -1000, STR "AB", STR "AB".
    {
        uint8_t pool[] = {
            RBC_CONST_INT, 0x18, 0xFC, 0xFF, 0xFF,      // -1000
            RBC_CONST_STR, 2, 0, 'A', 'B',
            RBC_CONST_STR, 2, 0, 'A', 'B',
        };
        uint8_t code[] = {
            OP_PUSH_CONST, 0, 0, OP_STORE_GLOBAL, 0, 0, // g0 = -1000
            OP_PUSH_CONST, 1, 0,
            OP_PUSH_CONST, 2, 0,
            OP_EQ,                                      // "AB" == "AB"
            OP_JMP_IF_FALSE, 22, 0,
            OP_PUSH_I8, 1, OP_STORE_GLOBAL, 1, 0,       // g1 = 1
            OP_HALT,                                    // 22
        };
        size_t n = build(blob, code, sizeof code, 2, 4, pool, sizeof pool, 3);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == -1000);
        assert(vm.globals[1].tag == VM_VAL_INT && vm.globals[1].u == 1);
    }

    printf("vm_test: dispatch - arith, compares, globals, jumps, truthiness, budget\n");
}

// ---------------------------------------------------------------- frames

static void test_frames(void)
{
    vm_t vm;
    const char *err;
    uint8_t blob[256];
    uint32_t wake;

    // g0 = add(2, 3): args become locals 0/1, RET carries the result back.
    {
        uint8_t code[] = {
            OP_PUSH_I8, 2,            //  0
            OP_PUSH_I8, 3,            //  2
            OP_CALL_FN, 12, 0, 2,     //  4  call add at 12, argc 2
            OP_STORE_GLOBAL, 0, 0,    //  8
            OP_HALT,                  // 11
            OP_LOAD_LOCAL, 0,         // 12  add:
            OP_LOAD_LOCAL, 1,         // 14
            OP_ADD,                   // 16
            OP_RET,                   // 17
        };
        size_t n = build(blob, code, sizeof code, 1, 8, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 5);
    }

    // Unbounded recursion hits VM_FRAMES_MAX and traps, at the CALL's pc.
    {
        uint8_t code[] = {
            OP_CALL_FN, 4, 0, 0,      //  0
            OP_CALL_FN, 4, 0, 0,      //  4  f: f()
            OP_RET,                   //  8
        };
        size_t n = build(blob, code, sizeof code, 0, 8, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 1000, 0, &wake) == VM_FAULT);
        assert(vm_fault_kind(&vm) == VM_TRAP_CALLDEPTH && vm_fault_pc(&vm) == 4);
    }

    // A top-level RET is a clean exit, value or no value.
    {
        uint8_t code[] = { OP_PUSH_NIL, OP_RET };
        size_t n = build(blob, code, sizeof code, 0, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
    }
    {
        uint8_t code[] = { OP_RET };
        size_t n = build(blob, code, sizeof code, 0, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
    }

    // An uninitialized local reads as nil (function stores it to a global;
    // caller checks the tag).
    {
        uint8_t code[] = {
            OP_CALL_FN, 8, 0, 0,      //  0
            OP_STORE_GLOBAL, 0, 0,    //  4
            OP_HALT,                  //  7
            OP_LOAD_LOCAL, 5,         //  8  f: return (unset) local 5
            OP_RET,                   // 10
        };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(vm.globals[0].tag == VM_VAL_NIL);
    }

    printf("vm_test: frames - CALL_FN/RET, locals, recursion depth, clean EXITED\n");
}

// ---------------------------------------------------------------- syscalls

// The canned backend (tests/vm_stub_api.c).
extern char     stub_shown[32];
extern int      stub_show_count;
extern int      stub_gesture;
extern bool     stub_text_ready;
extern char     stub_text[32];
extern int32_t  stub_i2c_result;
extern bool     stub_i2c_write_ok;
extern uint8_t  stub_i2c_addr, stub_i2c_reg, stub_i2c_val;
extern bool     stub_p30;
extern bool     stub_hid_ok;
extern uint8_t  stub_hid_slot, stub_hid_a, stub_hid_b;
extern int      stub_hid_calls;
extern int32_t  stub_ble;
extern int32_t  stub_ble_event;

static void test_syscalls(void)
{
    vm_t vm;
    const char *err;
    uint8_t blob[600];
    uint32_t wake;

    // sleep(100) suspends with the wake out-param; resume continues after it.
    {
        uint8_t code[] = {
            OP_PUSH_I8, 100,
            OP_SYSCALL, RBC_SYS_SLEEP, 1,
            OP_PUSH_I8, 9,
            OP_STORE_GLOBAL, 0, 0,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        wake = 0;
        assert(vm_run(&vm, 100, 0, &wake) == VM_SLEEP && wake == 100);
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 9);
    }

    // sleep(FOREVER): FOREVER is the int constant 0xFFFFFFFF == GUEST_WAKE_ON_EVENT.
    {
        uint8_t pool[] = { RBC_CONST_INT, 0xFF, 0xFF, 0xFF, 0xFF };
        uint8_t code[] = {
            OP_PUSH_CONST, 0, 0,
            OP_SYSCALL, RBC_SYS_SLEEP, 1,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 0, 4, pool, sizeof pool, 1);
        assert(vm_load(&vm, blob, n, &err));
        wake = 0;
        assert(vm_run(&vm, 100, 0, &wake) == VM_SLEEP);
        assert(wake == GUEST_WAKE_ON_EVENT);
    }

    // "0" .. 7 -> "07": CONCAT coerces int to decimal; show() captures it.
    {
        uint8_t pool[] = { RBC_CONST_STR, 1, 0, '0' };
        uint8_t code[] = {
            OP_PUSH_CONST, 0, 0,
            OP_PUSH_I8, 7,
            OP_CONCAT,
            OP_SYSCALL, RBC_SYS_SHOW, 1,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 0, 4, pool, sizeof pool, 1);
        assert(vm_load(&vm, blob, n, &err));
        stub_show_count = 0;
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(stub_show_count == 1 && strcmp(stub_shown, "07") == 0);
    }

    // Negative ints coerce with their sign: 0 - 45 .. "" -> "-45".
    {
        uint8_t pool[] = { RBC_CONST_STR, 0, 0 };
        uint8_t code[] = {
            OP_PUSH_I8, (uint8_t)-45,
            OP_PUSH_CONST, 0, 0,
            OP_CONCAT,
            OP_SYSCALL, RBC_SYS_SHOW, 1,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 0, 4, pool, sizeof pool, 1);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(strcmp(stub_shown, "-45") == 0);
    }

    // battery() -> the stub's canned 4012.
    {
        uint8_t code[] = {
            OP_SYSCALL, RBC_SYS_BATTERY, 0,
            OP_STORE_GLOBAL, 0, 0,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 4012);
    }

    // hour()/minute() from the canned clock.
    {
        uint8_t code[] = {
            OP_SYSCALL, RBC_SYS_HOUR, 0,
            OP_STORE_GLOBAL, 0, 0,
            OP_SYSCALL, RBC_SYS_MINUTE, 0,
            OP_STORE_GLOBAL, 1, 0,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 2, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 12);
        assert(vm.globals[1].tag == VM_VAL_INT && vm.globals[1].u == 34);
    }

    // poll_gesture(): stub queues LONG_TAP -> 2, then empty -> 0.
    {
        uint8_t code[] = {
            OP_SYSCALL, RBC_SYS_POLL_GESTURE, 0,
            OP_STORE_GLOBAL, 0, 0,
            OP_SYSCALL, RBC_SYS_POLL_GESTURE, 0,
            OP_STORE_GLOBAL, 1, 0,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 2, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        stub_gesture = SCRIPT_GESTURE_LONG_TAP;
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(g0_int(&vm) == 2);
        assert(vm.globals[1].u == 0);
    }

    // text_ready()/get_text(): pushed text reaches the guest as a str.
    {
        uint8_t code[] = {
            OP_SYSCALL, RBC_SYS_TEXT_READY, 0,
            OP_STORE_GLOBAL, 0, 0,
            OP_SYSCALL, RBC_SYS_GET_TEXT, 0,
            OP_SYSCALL, RBC_SYS_SHOW, 1,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 1, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        stub_text_ready = true;
        strcpy(stub_text, "JOEY");
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(vm.globals[0].tag == VM_VAL_BOOL && vm.globals[0].u == 1);
        assert(strcmp(stub_shown, "JOEY") == 0);
    }

    // len(sub("HELLO", 1, 3)) == 3, and the window is "ELL".
    {
        uint8_t pool[] = { RBC_CONST_STR, 5, 0, 'H', 'E', 'L', 'L', 'O' };
        uint8_t code[] = {
            OP_PUSH_CONST, 0, 0,
            OP_PUSH_I8, 1,
            OP_PUSH_I8, 3,
            OP_SYSCALL, RBC_SYS_SUB, 3,
            OP_DUP,
            OP_SYSCALL, RBC_SYS_SHOW, 1,
            OP_SYSCALL, RBC_SYS_LEN, 1,
            OP_STORE_GLOBAL, 0, 0,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 1, 8, pool, sizeof pool, 1);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(strcmp(stub_shown, "ELL") == 0);
        assert(g0_int(&vm) == 3);
    }

    // sub windows cyclically: sub("ABC", 2, 4) == "CABC" (the marquee wrap).
    {
        uint8_t pool[] = { RBC_CONST_STR, 3, 0, 'A', 'B', 'C' };
        uint8_t code[] = {
            OP_PUSH_CONST, 0, 0,
            OP_PUSH_I8, 2,
            OP_PUSH_I8, 4,
            OP_SYSCALL, RBC_SYS_SUB, 3,
            OP_SYSCALL, RBC_SYS_SHOW, 1,
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 0, 8, pool, sizeof pool, 1);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_EXITED);
        assert(strcmp(stub_shown, "CABC") == 0);
    }

    // A concat past VM_SCRATCH faults, and never escapes.
    {
        uint8_t pool[5 + 100];
        pool[0] = RBC_CONST_STR; pool[1] = 100; pool[2] = 0;
        memset(pool + 3, 'A', 100);
        uint8_t code[] = {
            OP_PUSH_CONST, 0, 0,
            OP_PUSH_CONST, 0, 0,
            OP_CONCAT,                 // 100 + 100 > VM_SCRATCH(128)
            OP_HALT,
        };
        size_t n = build(blob, code, sizeof code, 0, 4, pool, 103, 1);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_FAULT);
        assert(vm_fault_kind(&vm) == VM_TRAP_SCRATCH);
    }

    // show(5) is a type error, cleanly trapped.
    {
        uint8_t code[] = { OP_PUSH_I8, 5, OP_SYSCALL, RBC_SYS_SHOW, 1, OP_HALT };
        size_t n = build(blob, code, sizeof code, 0, 4, NULL, 0, 0);
        assert(vm_load(&vm, blob, n, &err));
        assert(vm_run(&vm, 100, 0, &wake) == VM_FAULT);
        assert(vm_fault_kind(&vm) == VM_TRAP_TYPE);
    }

    printf("vm_test: syscalls - sleep suspend/resume, show, time, gesture, text, len/sub, scratch\n");
}

// ---------------------------------------------------------------- adversarial

// Every malformed blob must FAULT with the expected kind — never escape.
// (An actual escape would also trip ASan/UBSan, which are on in this build.)
static void expect_fault(const uint8_t *code, size_t code_len,
                         const uint8_t *pool, size_t pool_len, uint16_t nconst,
                         int kind, const char *what)
{
    vm_t vm;
    const char *err;
    uint8_t blob[256];
    uint32_t wake;
    size_t n = build(blob, code, (uint16_t)code_len, 2, 8, pool, pool_len, nconst);
    assert(vm_load(&vm, blob, n, &err));
    vm_result_t r = vm_run(&vm, 1000, 0, &wake);
    if (r != VM_FAULT || vm_fault_kind(&vm) != kind) {
        fprintf(stderr, "adversarial '%s': result %d kind %d (wanted FAULT kind %d)\n",
                what, (int)r, vm_fault_kind(&vm), kind);
        assert(0);
    }
}

static void test_adversarial(void)
{
    {   // PUSH_CONST index past the pool
        uint8_t pool[] = { RBC_CONST_INT, 1, 0, 0, 0 };
        uint8_t code[] = { OP_PUSH_CONST, 9, 0, OP_HALT };
        expect_fault(code, sizeof code, pool, sizeof pool, 1, VM_TRAP_CONST, "const index");
    }
    {   // LOAD_GLOBAL past globals_count (2)
        uint8_t code[] = { OP_LOAD_GLOBAL, 5, 0, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_GLOBAL, "global slot");
    }
    {   // JMP past code_len
        uint8_t code[] = { OP_JMP, 0xFF, 0x7F, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_PC, "jump target");
    }
    {   // STORE_LOCAL with no frame at all
        uint8_t code[] = { OP_PUSH_I8, 1, OP_STORE_LOCAL, 0, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_LOCAL, "local, no frame");
    }
    {   // LOAD_LOCAL slot past VM_LOCALS_MAX inside a real frame
        uint8_t code[] = { OP_CALL_FN, 4, 0, 0,
                           OP_LOAD_LOCAL, VM_LOCALS_MAX, OP_RET };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_LOCAL, "local slot cap");
    }
    {   // ADD on a string
        uint8_t pool[] = { RBC_CONST_STR, 1, 0, 'X' };
        uint8_t code[] = { OP_PUSH_I8, 1, OP_PUSH_CONST, 0, 0, OP_ADD, OP_HALT };
        expect_fault(code, sizeof code, pool, sizeof pool, 1, VM_TRAP_TYPE, "add str");
    }
    {   // operand truncated at end of code
        uint8_t code[] = { OP_PUSH_I8, 1, OP_STORE_GLOBAL, 0 };  // u16 cut short
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_OPERAND, "truncated operand");
    }
    {   // CALL_FN to an out-of-range offset
        uint8_t code[] = { OP_CALL_FN, 0xFF, 0x7F, 0, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_PC, "call target");
    }
    {   // CALL_FN asking for more args than a frame can hold
        uint8_t code[] = { OP_CALL_FN, 0, 0, VM_LOCALS_MAX + 1, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_CALLDEPTH, "argc cap");
    }
    {   // POP on an empty stack
        uint8_t code[] = { OP_POP, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_STACK, "pop empty");
    }
    {   // a callee popping through its frame floor into the caller's stack
        uint8_t code[] = { OP_PUSH_I8, 7,          // caller's value
                           OP_CALL_FN, 6, 0, 0,    // argc 0: floor above the 7
                           OP_POP, OP_RET };       // callee pops the caller's 7
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_STACK, "frame floor");
    }
    {   // unknown opcode
        uint8_t code[] = { 0xEE, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_BADOP, "bad opcode");
    }
    {   // syscall index past the table
        uint8_t code[] = { OP_SYSCALL, RBC_SYS_COUNT, 0, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_SYSCALL, "syscall index");
    }
    {   // syscall with the wrong argc
        uint8_t code[] = { OP_SYSCALL, RBC_SYS_MILLIS, 2, OP_HALT };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_SYSCALL, "syscall argc");
    }
    {   // sub with a negative count
        uint8_t pool[] = { RBC_CONST_STR, 2, 0, 'A', 'B' };
        uint8_t code[] = { OP_PUSH_CONST, 0, 0, OP_PUSH_I8, 0, OP_PUSH_I8, (uint8_t)-1,
                           OP_SYSCALL, RBC_SYS_SUB, 3, OP_HALT };
        expect_fault(code, sizeof code, pool, sizeof pool, 1, VM_TRAP_TYPE, "sub negative");
    }
    {   // running off the end of code (no HALT)
        uint8_t code[] = { OP_PUSH_I8, 1, OP_POP };
        expect_fault(code, sizeof code, NULL, 0, 0, VM_TRAP_PC, "pc off the end");
    }

    printf("vm_test: adversarial - every malformed blob faults, none escapes\n");
}

// ---------------------------------------------------------------- guest

static void test_guest(void)
{
    // A blob that shows "HI" then sleep(FOREVER), staged through the
    // loader in two chunks, mounted as the VM guest, driven by step().
    uint8_t pool[] = { RBC_CONST_STR, 2, 0, 'H', 'I' };
    uint8_t code[] = {
        OP_PUSH_CONST, 0, 0,
        OP_SYSCALL, RBC_SYS_SHOW, 1,
        OP_PUSH_CONST, 1, 0,
        OP_SYSCALL, RBC_SYS_SLEEP, 1,
        OP_HALT,
    };
    uint8_t forever[] = { RBC_CONST_INT, 0xFF, 0xFF, 0xFF, 0xFF };
    uint8_t both[sizeof pool + sizeof forever];
    memcpy(both, pool, sizeof pool);
    memcpy(both + sizeof pool, forever, sizeof forever);
    uint8_t blob[128];
    size_t n = build(blob, code, sizeof code, 0, 4, both, sizeof both, 2);

    // A wrong CRC refuses AND discards the stage (a failed transfer
    // means re-push from begin, not retry the CRC).
    const uint8_t *staged;
    size_t staged_len;
    assert(loader_begin((uint32_t)n));
    assert(loader_chunk(blob, n));
    assert(!loader_end(rbc_crc32(blob, n) ^ 1, &staged, &staged_len));
    assert(!loader_end(rbc_crc32(blob, n), &staged, &staged_len));

    // Staged in two chunks, ended with the right CRC -> the bytes.
    assert(loader_begin((uint32_t)n));
    assert(loader_chunk(blob, 5));
    assert(loader_chunk(blob + 5, n - 5));
    assert(loader_end(rbc_crc32(blob, n), &staged, &staged_len));
    assert(staged_len == n && memcmp(staged, blob, n) == 0);

    // Overflow of the declared total is refused at the chunk.
    assert(loader_begin(4));
    assert(!loader_chunk(blob, 5));

    // Mount + drive.
    const char *err = NULL;
    assert(loader_begin((uint32_t)n) && loader_chunk(blob, n));
    assert(loader_end(rbc_crc32(blob, n), &staged, &staged_len));
    assert(vm_guest_load(staged, staged_len, &err) && !err);
    stub_show_count = 0;
    VM_GUEST.init();
    uint32_t r = VM_GUEST.step();
    assert(r == GUEST_WAKE_ON_EVENT);            // sleep(FOREVER)
    assert(stub_show_count == 1 && strcmp(stub_shown, "HI") == 0);
    assert(vm_guest_last_result() == VM_SLEEP);

    // init() again = clean slate: it shows again.
    VM_GUEST.init();
    VM_GUEST.step();
    assert(stub_show_count == 2);

    printf("vm_test: guest - loader staging/CRC, VM_GUEST init/step mapping\n");
}

// ---------------------------------------------------------------- lines

static void test_lines(void)
{
    vm_t vm;
    const char *err;
    uint8_t blob[256];
    uint32_t wake;

    // pairs {(0,1),(4,3)}: a fault at pc 4 is line 3; at pc 2, line 1.
    // code: PUSH_I8 1; PUSH_I8 0; DIV (pc 4) -> DIV0.
    uint8_t code[] = { OP_PUSH_I8, 1, OP_PUSH_I8, 0, OP_DIV, OP_HALT };
    uint8_t pairs[] = { 0, 0, 1, 0, 4, 0, 3, 0 };
    size_t n = build_lines(blob, code, sizeof code, 0, 4, NULL, 0, 0, pairs, 2);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 100, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_DIV0 && vm_fault_pc(&vm) == 4);
    assert(vm_fault_line(&vm) == 3);

    // A fault before the second pair's offset maps to the first pair.
    // Same 6-byte layout, but POP faults immediately at pc 0.
    uint8_t code2[] = { OP_POP, OP_PUSH_I8, 1, OP_PUSH_I8, 0, OP_DIV };
    size_t n2 = build_lines(blob, code2, sizeof code2, 0, 4, NULL, 0, 0, pairs, 2);
    assert(vm_load(&vm, blob, n2, &err));
    assert(vm_run(&vm, 100, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_STACK);
    assert(vm_fault_line(&vm) == 1);

    // No pairs: line reads 0 (unknown).
    uint8_t code3[] = { OP_POP, OP_HALT };
    size_t n3 = build(blob, code3, sizeof code3, 0, 4, NULL, 0, 0);
    assert(vm_load(&vm, blob, n3, &err));
    assert(vm_run(&vm, 100, 0, &wake) == VM_FAULT);
    assert(vm_fault_line(&vm) == 0);

    // An unsorted table is rejected at load.
    uint8_t bad_order[] = { 4, 0, 3, 0, 0, 0, 1, 0 };
    size_t n4 = build_lines(blob, code, sizeof code, 0, 4, NULL, 0, 0, bad_order, 2);
    err = NULL;
    assert(!vm_load(&vm, blob, n4, &err) && err);

    // A pair offset at/past code_len is rejected at load.
    uint8_t bad_off[] = { 6, 0, 1, 0 };   // code_len is 6
    size_t n5 = build_lines(blob, code, sizeof code, 0, 4, NULL, 0, 0, bad_off, 1);
    err = NULL;
    assert(!vm_load(&vm, blob, n5, &err) && err);

    // A count that overruns the blob is rejected at load.
    size_t n6 = build_lines(blob, code, sizeof code, 0, 4, NULL, 0, 0, pairs, 2);
    blob[RBC_HEADER_SIZE] = 0xFF;   // no pool: the count word is first
    err = NULL;
    assert(!vm_load(&vm, blob, n6, &err) && err);

    printf("vm_test: lines - pc->line lookup, unsorted/oob/overrun rejected\n");
}

// --load-check: vm_load a blob from stdin, report OK/err. The compiler's
// round-trip test pipes its output through this — the one place the
// Python emitter and the C loader meet before the ring does.
static int load_check(void)
{
    static uint8_t blob[4096];
    size_t n = fread(blob, 1, sizeof blob, stdin);
    vm_t vm;
    const char *err = "blob too large";
    if (n < sizeof blob && vm_load(&vm, blob, n, &err)) {
        printf("OK\n");
        return 0;
    }
    printf("err: %s\n", err);
    return 1;
}

// ---------------------------------------------------------------- i2c

static void test_i2c_syscalls(void)
{
    vm_t vm;
    uint8_t blob[128];
    const char *err;
    uint32_t wake;

    // read: args arrive addr-then-reg; the stub's answer lands on the stack.
    stub_i2c_result = 0x11;
    uint8_t rd[] = { OP_PUSH_I8, 0x18, OP_PUSH_I8, 0x0F,
                     OP_SYSCALL, RBC_SYS_I2C_READ, 2,
                     OP_STORE_GLOBAL, 0, 0, OP_HALT };
    size_t n = build(blob, rd, sizeof rd, 1, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_INT && (int32_t)vm.globals[0].u == 0x11);
    assert(stub_i2c_addr == 0x18 && stub_i2c_reg == 0x0F);

    // read with a bus condition: -1 comes through as an int, no trap.
    stub_i2c_result = -1;
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_INT && (int32_t)vm.globals[0].u == -1);
    stub_i2c_result = 0x11;

    // write: three args, bool result, stub records all three.
    uint8_t wr[] = { OP_PUSH_I8, 0x18, OP_PUSH_I8, 0x20, OP_PUSH_I8, 0x57,
                     OP_SYSCALL, RBC_SYS_I2C_WRITE, 3,
                     OP_STORE_GLOBAL, 0, 0, OP_HALT };
    n = build(blob, wr, sizeof wr, 1, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_BOOL && vm.globals[0].u == 1);
    assert(stub_i2c_addr == 0x18 && stub_i2c_reg == 0x20 && stub_i2c_val == 0x57);

    // p30: no args, bool result.
    stub_p30 = true;
    uint8_t p3[] = { OP_SYSCALL, RBC_SYS_P30, 0,
                     OP_STORE_GLOBAL, 0, 0, OP_HALT };
    n = build(blob, p3, sizeof p3, 1, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_BOOL && vm.globals[0].u == 1);

    // out-of-range COMPUTED addr (200 = 100+100) traps SYSCALL (S4).
    uint8_t oor[] = { OP_PUSH_I8, 100, OP_PUSH_I8, 100, OP_ADD,
                      OP_PUSH_I8, 0x0F,
                      OP_SYSCALL, RBC_SYS_I2C_READ, 2, OP_HALT };
    n = build(blob, oor, sizeof oor, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_SYSCALL);

    // negative addr traps SYSCALL.
    uint8_t neg[] = { OP_PUSH_I8, (uint8_t)-1, OP_PUSH_I8, 0x0F,
                      OP_SYSCALL, RBC_SYS_I2C_READ, 2, OP_HALT };
    n = build(blob, neg, sizeof neg, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_SYSCALL);

    // out-of-range val on write (300 = 127+127+46) traps SYSCALL.
    uint8_t big[] = { OP_PUSH_I8, 0x18, OP_PUSH_I8, 0x20,
                      OP_PUSH_I8, 127, OP_PUSH_I8, 127, OP_ADD,
                      OP_PUSH_I8, 46, OP_ADD,
                      OP_SYSCALL, RBC_SYS_I2C_WRITE, 3, OP_HALT };
    n = build(blob, big, sizeof big, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_SYSCALL);

    // wrong argc for a new index traps SYSCALL (the arity table).
    uint8_t bad[] = { OP_PUSH_I8, 0x18,
                      OP_SYSCALL, RBC_SYS_I2C_READ, 1, OP_HALT };
    n = build(blob, bad, sizeof bad, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_SYSCALL);

    // non-int arg (nil) traps TYPE (pop_int's discipline, not S4's).
    uint8_t nil[] = { OP_PUSH_I8, 0x18, OP_PUSH_NIL,
                      OP_SYSCALL, RBC_SYS_I2C_READ, 2, OP_HALT };
    n = build(blob, nil, sizeof nil, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_TYPE);

    puts("OK i2c syscalls");
}

static void test_hid_syscalls(void)
{
    vm_t vm;
    uint8_t blob[128];
    const char *err;
    uint32_t wake;

    // hid: args arrive slot,a,b; bool verdict lands on the stack.
    stub_hid_ok = true; stub_hid_calls = 0;
    uint8_t hd[] = { OP_PUSH_I8, 0, OP_PUSH_I8, 0x08, OP_PUSH_I8, 0x19,
                     OP_SYSCALL, RBC_SYS_HID, 3,
                     OP_STORE_GLOBAL, 0, 0, OP_HALT };
    size_t n = build(blob, hd, sizeof hd, 1, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_BOOL && vm.globals[0].u == 1);
    assert(stub_hid_slot == 0 && stub_hid_a == 0x08 && stub_hid_b == 0x19);
    assert(stub_hid_calls == 1);

    // backpressure comes through as false, no trap (B5: a VALUE).
    stub_hid_ok = false;
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_BOOL && vm.globals[0].u == 0);
    stub_hid_ok = true;

    // ble: no args, int ladder.
    stub_ble = 3;
    uint8_t bl[] = { OP_SYSCALL, RBC_SYS_BLE, 0,
                     OP_STORE_GLOBAL, 0, 0, OP_HALT };
    n = build(blob, bl, sizeof bl, 1, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_INT && (int32_t)vm.globals[0].u == 3);

    // computed slot 2 (1+1) reaches the stub: mouse slots are in range.
    stub_hid_calls = 0;
    uint8_t ms[] = { OP_PUSH_I8, 1, OP_PUSH_I8, 1, OP_ADD,
                     OP_PUSH_I8, 1, OP_PUSH_I8, 0,
                     OP_SYSCALL, RBC_SYS_HID, 3,
                     OP_STORE_GLOBAL, 0, 0, OP_HALT };
    n = build(blob, ms, sizeof ms, 1, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(stub_hid_slot == 2 && stub_hid_calls == 1);

    // computed slot 4 (2+2) traps SYSCALL (B3 range: slot 0..3).
    uint8_t oor[] = { OP_PUSH_I8, 2, OP_PUSH_I8, 2, OP_ADD,
                      OP_PUSH_I8, 0, OP_PUSH_I8, 0,
                      OP_SYSCALL, RBC_SYS_HID, 3, OP_HALT };
    n = build(blob, oor, sizeof oor, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_SYSCALL);

    // byte arg 300 (127+127+46) traps SYSCALL.
    uint8_t big[] = { OP_PUSH_I8, 0,
                      OP_PUSH_I8, 127, OP_PUSH_I8, 127, OP_ADD,
                      OP_PUSH_I8, 46, OP_ADD, OP_PUSH_I8, 0,
                      OP_SYSCALL, RBC_SYS_HID, 3, OP_HALT };
    n = build(blob, big, sizeof big, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_SYSCALL);

    // wrong argc traps SYSCALL (the arity table).
    uint8_t bad[] = { OP_PUSH_I8, 0, OP_PUSH_I8, 0,
                      OP_SYSCALL, RBC_SYS_HID, 2, OP_HALT };
    n = build(blob, bad, sizeof bad, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_SYSCALL);

    // nil arg traps TYPE (pop_int's discipline).
    uint8_t nil[] = { OP_PUSH_I8, 0, OP_PUSH_I8, 0, OP_PUSH_NIL,
                      OP_SYSCALL, RBC_SYS_HID, 3, OP_HALT };
    n = build(blob, nil, sizeof nil, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_TYPE);

    puts("OK hid syscalls");
}

static void test_ble_event_syscall(void)
{
    vm_t vm;
    uint8_t blob[64];
    const char *err;
    uint32_t wake;

    stub_ble_event = 2;
    uint8_t ev[] = { OP_SYSCALL, RBC_SYS_BLE_EVENT, 0,
                     OP_STORE_GLOBAL, 0, 0, OP_HALT };
    size_t n = build(blob, ev, sizeof ev, 1, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_INT && (int32_t)vm.globals[0].u == 2);

    stub_ble_event = -1;                       // empty queue is a value
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_EXITED);
    assert(vm.globals[0].tag == VM_VAL_INT && (int32_t)vm.globals[0].u == -1);

    uint8_t bad[] = { OP_PUSH_I8, 0,
                      OP_SYSCALL, RBC_SYS_BLE_EVENT, 1, OP_HALT };
    n = build(blob, bad, sizeof bad, 0, 8, NULL, 0, 0);
    assert(vm_load(&vm, blob, n, &err));
    assert(vm_run(&vm, 64, 0, &wake) == VM_FAULT);
    assert(vm_fault_kind(&vm) == VM_TRAP_SYSCALL);

    puts("OK ble_event syscall");
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--load-check") == 0)
        return load_check();
    test_loader();
    test_dispatch();
    test_frames();
    test_syscalls();
    test_i2c_syscalls();
    test_hid_syscalls();
    test_ble_event_syscall();
    test_adversarial();
    test_guest();
    test_lines();
    printf("vm_test: all green\n");
    return 0;
}
