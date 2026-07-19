// sr08_hal_ring.h -- ring-only extras beside the four-backend contract
// (sr08_hal.h). Included by the ring host (user_proxr.c, user_periph_setup.c)
// and sr08_hal_ring.c ONLY. The emulator never sees this.
#ifndef SR08_HAL_RING_H
#define SR08_HAL_RING_H

#include <stdbool.h>
#include <stdint.h>

// docket #8: SUOTA blanks the panel for the whole transfer, regardless of
// the script's power intent; the intent is latched and restored on unlock.
void sr08_ring_ota_lock(bool locked);

// The boot-loop breaker (3b spec decision 5c). Boot accounting under a
// .noinit magic pattern that survives watchdog resets: three consecutive
// boots that never reach the healthy mark and both the console profile add
// and the supervisor arm are skipped -- a plain advertising, SUOTA-able ring.
void sr08_ring_persist_capture(void);      // X0c EXPERIMENT: snapshot the band BEFORE strike/latch
void sr08_ring_breaker_boot_strike(void);  // FIRST thing every boot (pre-GATT-db)
bool sr08_ring_breaker_tripped(void);      // >3 strikes
void sr08_ring_breaker_healthy(void);      // 60s-uptime timer: clear the count
bool sr08_ring_breaker_clear(void);        // console verb; always true

// A5 safeboot mark: consumed FIRST thing every boot, after the strike, so
// nothing that reads sr08_safeboot_active() ever sees a stale mark. Lives
// just past the breaker in the same retention region (dies with power).
void sr08_ring_safeboot_latch(void);       // FIRST thing every boot, after the strike

// wkupct registration (both-edge capture via polarity flipping). Called at
// boot and by periph_init on every wake from sleep.
void sr08_ring_touch_bootstrap(void);

// timer0 scan-clock setup; periph_init re-runs it after peripheral power-up.
void start_refresh_timer(void);

// Bench diagnostic (3b clock investigation): the raw BLE slot clock, for
// the ring-only clk verb. Remove when the clock is verified across sleep.
uint32_t sr08_ring_raw_slots(void);

// BLE arc B7: the pairing-window latch set by sr08_pair_window_set().
// Task 10's security callbacks read it to gate pairing acceptance.
bool sr08_ring_pair_window(void);

#endif
