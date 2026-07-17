// vm_guest.h — the VM packaged as a guest (Phase 5). The supervisor
// mounts a validated blob here and swaps VM_GUEST in through the
// selector; vm.c itself knows nothing of guests.
#ifndef SR08_VM_GUEST_H
#define SR08_VM_GUEST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "supervisor/guest.h"
#include "vm/vm.h"

extern const guest_vtable_t VM_GUEST;

// Validate + mount a staged blob (vm_load under the hood). The blob must
// stay alive while VM_GUEST runs (the loader's staging buffer does).
bool vm_guest_load(const uint8_t *blob, size_t len, const char **err);

// The last vm_run outcome, for the supervisor's fault/done handling:
// VM_SLEEP/VM_SLICE = still running; VM_EXITED/VM_FAULT = finished.
vm_result_t vm_guest_last_result(void);
uint32_t    vm_guest_fault_pc(void);
int         vm_guest_fault_kind(void);
uint16_t    vm_guest_fault_line(void);   // 0 = unknown
bool        vm_guest_ready(void);        // a validated blob is mounted

#endif
