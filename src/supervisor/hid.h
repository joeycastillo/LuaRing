// hid.h — the HID half of the BLE waist (spec B2-B5): per-slot last
// report, the in-flight cap, the readiness ladder, release-all. Portable;
// the radio lives behind sr08_hid_emit (B9: the console precedent).
#ifndef SR08_SUP_HID_H
#define SR08_SUP_HID_H

#include <stdbool.h>
#include <stdint.h>

#define SUP_HID_SLOTS        2u
#define SUP_HID_INFLIGHT_CAP 2u   // B5; §8.2 tunes this on the bench

void     sup_hid_init(void);
bool     sup_hid_send(uint8_t slot, uint8_t a, uint8_t b);  // the script path
int32_t  sup_hid_ladder(void);
void     sup_hid_ladder_set(int32_t level);   // host feed; clamps 0..3
void     sup_hid_tx_done(void);               // host completed one report
void     sup_hid_release_all(void);           // B4: zero every dirty slot
void     sup_hid_last(uint8_t slot, uint8_t out[2]);
uint32_t sup_hid_count(uint8_t slot);

// B12: the seeded inbound queue. Ladder transitions enqueue the level
// just entered; a parked script polls them (drop-oldest, ANCS grows it).
int32_t  sup_hid_event_poll(void);            // -1 empty, else ladder entered
void     sup_hid_event_drain(void);           // a fresh guest inherits nothing

// The HID MODE (9.5): a guest that calls a BLE builtin is a HID guest;
// the identity is presented on that rising edge and reverted at S6.
void sup_hid_arm(void);      // idempotent; first call presents the identity
void sup_hid_disarm(void);   // S6: revert identity + (if a host engaged) disconnect
bool sup_hid_armed(void);

// Task 10: recompute the advertised identity (HID while a guest is armed OR
// the pairing window is open). Called once per supervisor step so a window
// opening/closing flips the identity even with no guest change.
void sup_hid_reconcile(void);

#endif
