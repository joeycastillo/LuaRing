#ifndef SR08_TUNING_H
#define SR08_TUNING_H

// Provisional; tuned on hardware at 3b. Duration >= threshold is long.
#define SR08_LONG_TAP_MS 600u

// Reserved: D17 abort-hold threshold goes here when Q3 decides it (Phase 3).

// Marquee cadence (supervisor-side; spec P3a-4).
#define SR08_SCROLL_MS 400u

// Battery cache staleness (spec P3a-6).
#define SR08_BATTERY_STALE_MS 5000u

#endif
