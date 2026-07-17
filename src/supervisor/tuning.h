#ifndef SR08_TUNING_H
#define SR08_TUNING_H

// Provisional; tuned on hardware at 3b. Duration >= threshold is long.
#define SR08_LONG_TAP_MS 600u

// D17 abort: hold this long and the supervisor takes the ring back,
// no matter what the guest is doing (Q3 decided 2026-07-16).
#define SR08_ABORT_HOLD_MS 5000u

// Battery cache staleness (spec P3a-6).
#define SR08_BATTERY_STALE_MS 5000u

#endif
