// rbc.h — the .rbc on-wire format: the shared truth, C side.
// The Python emitter (tools/suota/sr08_suota/lang/rbc.py) mirrors this
// byte for byte; a disagreement here fails silently later, so change
// both sides together. Little-endian throughout.
#ifndef SR08_RBC_H
#define SR08_RBC_H

#include <stddef.h>
#include <stdint.h>

#define RBC_MAGIC   "RBC1"
#define RBC_VERSION 1u

// Header, byte offsets (read field-by-field, never cast — the M0
// faults on unaligned access):
//    0  magic            "RBC1"
//    4  version          u8   (= RBC_VERSION)
//    5  flags            u8   (= 0; nonzero rejected)
//    6  globals_count    u16
//    8  max_stack_depth  u16
//   10  code_len         u16
//   12  const_count      u16
//   14  crc32            u32  (over everything after this field)
// then the constant pool (const_count entries), then code (code_len bytes).
#define RBC_HEADER_SIZE 18u
#define RBC_OFF_VERSION 4u
#define RBC_OFF_FLAGS   5u
#define RBC_OFF_GLOBALS 6u
#define RBC_OFF_MAXSTK  8u
#define RBC_OFF_CODELEN 10u
#define RBC_OFF_NCONST  12u
#define RBC_OFF_CRC     14u

// Constant-pool entry tags: tag u8, then payload —
// INT: i32; STR: len u16 then len bytes (no NUL).
#define RBC_CONST_INT 0u
#define RBC_CONST_STR 1u

// Opcodes. Operand widths are fixed per opcode.
enum {
    OP_PUSH_I8      = 0x01,  // i8               push int
    OP_PUSH_CONST   = 0x02,  // u16 idx          push pool[idx]
    OP_PUSH_NIL     = 0x03,
    OP_PUSH_TRUE    = 0x04,
    OP_PUSH_FALSE   = 0x05,
    OP_POP          = 0x06,
    OP_DUP          = 0x07,
    OP_LOAD_GLOBAL  = 0x10,  // u16 slot
    OP_STORE_GLOBAL = 0x11,  // u16 slot
    OP_LOAD_LOCAL   = 0x12,  // u8 slot
    OP_STORE_LOCAL  = 0x13,  // u8 slot
    OP_ADD          = 0x20,  // int binops; trap on non-int
    OP_SUB          = 0x21,
    OP_MUL          = 0x22,
    OP_DIV          = 0x23,  // floor division; trap on /0
    OP_MOD          = 0x24,  // trap on %0
    OP_EQ           = 0x28,  // compares -> bool
    OP_NE           = 0x29,
    OP_LT           = 0x2A,
    OP_LE           = 0x2B,
    OP_GT           = 0x2C,
    OP_GE           = 0x2D,
    OP_NOT          = 0x32,  // unary Lua-truthy negation (and/or lower to jumps)
    OP_CONCAT       = 0x33,  // pop b,a; push a..b into scratch
    OP_JMP          = 0x40,  // u16 abs
    OP_JMP_IF_FALSE = 0x41,  // u16 abs; pops, tests Lua truthiness
    OP_CALL_FN      = 0x50,  // u16 code_off, u8 argc
    OP_RET          = 0x51,
    OP_SYSCALL      = 0x52,  // u8 index, u8 argc
    OP_HALT         = 0x53,
};

// Builtin (syscall) indices — the compiler maps names to these,
// the VM dispatches on them.
enum {
    RBC_SYS_SHOW         = 0,   // show(s) -> nil
    RBC_SYS_POWER        = 1,   // power(on) -> nil
    RBC_SYS_HOUR         = 2,
    RBC_SYS_MINUTE       = 3,
    RBC_SYS_SECOND       = 4,
    RBC_SYS_YEAR         = 5,
    RBC_SYS_MONTH        = 6,
    RBC_SYS_DAY          = 7,
    RBC_SYS_MILLIS       = 8,
    RBC_SYS_BATTERY      = 9,
    RBC_SYS_POLL_GESTURE = 10,  // -> 0 none / 1 tap / 2 long-tap
    RBC_SYS_TEXT_READY   = 11,  // -> bool
    RBC_SYS_GET_TEXT     = 12,  // -> str
    RBC_SYS_SLEEP        = 13,  // sleep(ms) — suspends
    RBC_SYS_LEN          = 14,  // len(s) -> int
    RBC_SYS_SUB          = 15,  // sub(s, start, n) -> str, cyclic window
    RBC_SYS_I2C_READ     = 16,  // i2c_read(addr, reg) -> int; -1 = bus condition
    RBC_SYS_I2C_WRITE    = 17,  // i2c_write(addr, reg, val) -> bool
    RBC_SYS_P30          = 18,  // p30() -> bool; raw P3_0 level
    RBC_SYS_HID          = 19,  // hid(slot, a, b) -> bool; false = not ready
    RBC_SYS_BLE          = 20,  // ble() -> int; readiness ladder 0..3
    RBC_SYS_BLE_EVENT    = 21,  // ble_event() -> int; -1 none, else ladder entered
    RBC_SYS_COUNT        = 22,
};

// CRC-32, reflected 0xEDB88320 (same algorithm as tools/make_bin_ota.py
// and Python's zlib.crc32). Implemented in vm.c; shared so the loader,
// the staging buffer, and the test harness all agree.
uint32_t rbc_crc32(const uint8_t *p, size_t n);

#endif
