// shell.h — the idle shell (interim I2): supervisor UI in the guest slot.
// The boot default since the C face's deletion; renders the latched
// supervisor status, and offers the `run ?` re-run modal.
#ifndef SR08_SHELL_H
#define SR08_SHELL_H

#include <stdbool.h>

#include "supervisor/guest.h"

extern const guest_vtable_t SHELL_GUEST;

// The modal's confirming tap parks a request instead of swapping guests
// mid-step; the supervisor collects it AFTER the step returns (the same
// deferred pattern as the fault/done handler). Poll-and-clear.
bool shell_take_rerun(void);

// The carousel's PAIr? page commits the same deferred way: a parked
// request the supervisor collects after the step (Task 7 opens the
// window from it). Poll-and-clear.
bool shell_take_pair(void);

// The carousel's boot? page commits the same deferred way: a parked request
// the supervisor collects after the step, then sr08_reboot()s (bench
// guardrail -- the clean-slate escape when BLE trust wedges). Poll-and-clear.
bool shell_take_reboot(void);

// The carousel's SAFE? page commits the same deferred way: a parked request
// the supervisor collects after the step, arms the safeboot mark, then
// sr08_reboot()s -- rung 1, the unencrypted full-surface recovery boot (A5).
// Poll-and-clear.
bool shell_take_safeboot(void);

#endif
