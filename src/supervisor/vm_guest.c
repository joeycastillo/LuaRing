#include <stddef.h>

#include "api/sr08_script_api.h"   // GUEST_WAKE_ON_EVENT
#include "supervisor/tuning.h"
#include "supervisor/vm_guest.h"

static vm_t          vm;
static const uint8_t *blob;      // the loader's staging buffer
static size_t        blob_len;
static vm_result_t   last_result = VM_EXITED;   // nothing mounted yet
static bool          mounted;

bool vm_guest_load(const uint8_t *b, size_t len, const char **err)
{
    if (!vm_load(&vm, b, len, err)) {
        mounted = false;
        return false;
    }
    blob = b;
    blob_len = len;
    mounted = true;
    last_result = VM_SLEEP;
    return true;
}

vm_result_t vm_guest_last_result(void) { return last_result; }
uint32_t    vm_guest_fault_pc(void)    { return vm_fault_pc(&vm); }
int         vm_guest_fault_kind(void)  { return vm_fault_kind(&vm); }
uint16_t    vm_guest_fault_line(void)  { return vm_fault_line(&vm); }
bool        vm_guest_ready(void)       { return mounted; }

static void vm_guest_init(void)
{
    // A fresh run of the same blob: full reset (arena, pc, fault state).
    const char *err;
    if (!mounted || !vm_load(&vm, blob, blob_len, &err)) {
        last_result = VM_FAULT;   // can't happen for a once-validated blob
        return;
    }
    last_result = VM_SLEEP;
}

static uint32_t vm_guest_step(void)
{
    if (last_result == VM_EXITED || last_result == VM_FAULT)
        return GUEST_WAKE_ON_EVENT;   // finished; the supervisor reacts

    uint32_t wake = 0;
    last_result = vm_run(&vm, SR08_VM_OPS_PER_SLICE, 0, &wake);
    switch (last_result) {
    case VM_SLEEP: return wake;       // relative ms; FOREVER passes through
    case VM_SLICE: return 0;          // budget spent: run me again, radio first
    default:       return GUEST_WAKE_ON_EVENT;   // EXITED/FAULT: supervisor's move
    }
}

const guest_vtable_t VM_GUEST = { vm_guest_init, vm_guest_step };
