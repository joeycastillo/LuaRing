#ifndef SR08_TUNING_H
#define SR08_TUNING_H

// Provisional; tuned on hardware at 3b. Duration >= threshold is long.
#define SR08_LONG_TAP_MS 600u

// D17 abort: hold this long and the supervisor takes the ring back,
// no matter what the guest is doing (Q3 decided 2026-07-16).
#define SR08_ABORT_HOLD_MS 5000u

// Battery cache staleness (spec P3a-6).
#define SR08_BATTERY_STALE_MS 5000u

// The idle shell's wake window: how long a tap shows the status view,
// and the run? modal's timeout (interim spec §2 — one constant, both).
#define SR08_SHELL_WAKE_MS 10000u

// The fault view's two-beat alternation: trap name <-> "L <line>".
// (800 ms read as too quick on the bench, 2026-07-17.)
#define SR08_SHELL_FLASH_MS 1000u

// B7: how long the ring stays pairable after the door opens.
#define SR08_PAIR_WINDOW_MS 60000u

// VM ops per slice (Phase 5, spec §9): the D7 radio guarantee — control
// returns to the supervisor at most this many ops after it leaves, no
// matter what the guest does. Conservative default; tune on the bench.
#define SR08_VM_OPS_PER_SLICE 256u

#endif
