// vm.h — the bytecode VM's public face.
// Pure portable C; the same interpreter compiles for the emulator and the
// ring. Its only outward dependency is sr08_script_api.h, and only from
// the syscall table (vm_syscalls.c) — the VM never sees a register.
//
// The whole machine (pc, stacks, globals, scratch) lives in the vm_t
// arena, never on the C call stack, so suspend is `return` and resume is
// re-entry (Pawn-style, P5-3).
#ifndef SR08_VM_H
#define SR08_VM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The four exits of the one execution loop (spec §2.4).
typedef enum {
    VM_SLEEP,    // sleep(ms) syscall: wake at *out_wake_ms
    VM_SLICE,    // op budget spent, more to do — run me again
    VM_EXITED,   // clean completion (top-level RET / HALT)
    VM_FAULT,    // trapped; vm_fault_kind/vm_fault_pc say why and where
} vm_result_t;

// Trap kinds (vm_fault_kind) — reported over the console on FAULT.
enum {
    VM_TRAP_NONE = 0,
    VM_TRAP_PC,         // pc/jump/call target outside code
    VM_TRAP_BADOP,      // unknown opcode
    VM_TRAP_OPERAND,    // operand truncated at end of code
    VM_TRAP_STACK,      // operand-stack over/underflow
    VM_TRAP_TYPE,       // wrong tag for the operation
    VM_TRAP_DIV0,       // division or modulo by zero
    VM_TRAP_CONST,      // constant-pool index out of range
    VM_TRAP_GLOBAL,     // global slot out of range
    VM_TRAP_LOCAL,      // local slot out of range
    VM_TRAP_CALLDEPTH,  // call-frame overflow / too many args
    VM_TRAP_SCRATCH,    // string scratch exhausted
    VM_TRAP_SYSCALL,    // bad syscall index or argument count
};

// Arena caps — fixed VM parameters (spec §9): overflow traps at runtime;
// sized with headroom for the acceptance scripts. Header-declared needs
// (globals_count, max_stack_depth) are checked against these at load.
#define VM_GLOBALS_MAX 64
#define VM_STACK_MAX   64
#define VM_FRAMES_MAX  16
#define VM_LOCALS_MAX  16
#define VM_CONSTS_MAX  64
#define VM_SCRATCH     128

// A tagged value. `u` holds the int bits, the bool, or a packed string
// reference: (region:1 | offset:15 | len:16) — region 0 = the read-only
// constant pool, region 1 = the RW scratch. No opcode can form a raw
// pointer; every deref re-checks bounds. Layout is public only so vm_t
// can live wherever the host puts it — treat the fields as vm.c's.
typedef struct {
    uint8_t  tag;   // VM_VAL_*
    uint32_t u;
} vm_value_t;

enum { VM_VAL_NIL = 0, VM_VAL_BOOL, VM_VAL_INT, VM_VAL_STR };

typedef struct {
    uint16_t   ret_pc;
    uint8_t    base_sp;   // caller's stack floor: this frame can't pop below it
    vm_value_t locals[VM_LOCALS_MAX];
} vm_frame_t;

// The machine. Everything mutable is in here (the arena); the code and
// constant pool are read-only views into the caller-owned blob, which
// must outlive the VM.
typedef struct vm {
    // read-only views into the blob
    const uint8_t *code;
    const uint8_t *pool;
    const uint8_t *lines;      // pc->line pairs (u16 off, u16 line), sorted
    uint16_t line_count;
    uint16_t code_len, pool_len;
    uint16_t const_off[VM_CONSTS_MAX];   // entry offsets into pool
    uint16_t const_count;
    uint16_t globals_count;              // from the header
    uint16_t max_stack;                  // from the header, <= VM_STACK_MAX

    // the data arena
    vm_value_t globals[VM_GLOBALS_MAX];
    vm_value_t stack[VM_STACK_MAX];
    vm_frame_t frames[VM_FRAMES_MAX];
    uint8_t    scratch[VM_SCRATCH];
    uint16_t   pc;
    uint8_t    sp;             // operand-stack height
    uint8_t    fp;             // live frame count
    uint16_t   scratch_used;   // bump pointer; reset at each vm_run entry

    // status
    bool     faulted;
    uint8_t  fault_kind;
    uint16_t fault_pc;
} vm_t;

// Validate and mount a blob: header, CRC, arena caps, const-pool shape.
// On failure returns false and points *err at a static message. The blob
// is caller-owned and must outlive the VM. Resets the whole arena.
bool vm_load(vm_t *vm, const uint8_t *blob, size_t len, const char **err);

// Run up to `budget` ops from the current state. `now_ms` feeds sleep
// arithmetic; on VM_SLEEP, *out_wake_ms is the requested nap in ms
// (GUEST_WAKE_ON_EVENT for sleep(FOREVER)).
vm_result_t vm_run(vm_t *vm, unsigned budget, uint32_t now_ms, uint32_t *out_wake_ms);

uint32_t vm_fault_pc(const vm_t *vm);
int      vm_fault_kind(const vm_t *vm);
uint16_t vm_fault_line(const vm_t *vm);   // source line of the fault; 0 = unknown

#endif
