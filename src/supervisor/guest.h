// guest.h — the guest selector (Phase 5). The active guest is EITHER the
// compiled-in C face OR the VM; the supervisor's scheduler calls through
// this vtable and never knows which. At boot it is the face; `run` swaps
// in the VM; any reboot is a clean slate back to the face (the volatile
// regime — persistence is Phase 4). This seam is how the C face later
// withers to an idle shell.
#ifndef SR08_GUEST_H
#define SR08_GUEST_H

#include <stdint.h>

typedef struct {
    void     (*init)(void);
    uint32_t (*step)(void);   // same contract as guest_step: ms to next
} guest_vtable_t;             // deadline, GUEST_WAKE_ON_EVENT for event-only

// The C face (guest_init/guest_step from sr08_script_api.h), packaged.
// Defined in supervisor.c so face.c keeps its includes-nothing purity.
extern const guest_vtable_t FACE_GUEST;

void supervisor_set_guest(const guest_vtable_t *g);   // swap + re-init + reschedule
const guest_vtable_t *supervisor_active_guest(void);

#endif
