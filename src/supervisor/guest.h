// guest.h — the guest selector (Phase 5; the face withered at the
// interim). The active guest is EITHER the supervisor-owned idle shell
// (shell.h — the boot default) OR the VM; the scheduler calls through
// this vtable and never knows which. `run` or the shell's modal swaps
// in the VM; any reboot is a clean slate back to the shell (the
// volatile regime — persistence is Phase 4).
#ifndef SR08_GUEST_H
#define SR08_GUEST_H

#include <stdint.h>

typedef struct {
    void     (*init)(void);
    uint32_t (*step)(void);   // same contract as guest_step: ms to next
} guest_vtable_t;             // deadline, GUEST_WAKE_ON_EVENT for event-only

void supervisor_set_guest(const guest_vtable_t *g);   // swap + re-init + reschedule
const guest_vtable_t *supervisor_active_guest(void);

#endif
