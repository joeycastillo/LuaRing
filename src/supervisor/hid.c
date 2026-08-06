// hid.c — see hid.h. The one rule everywhere: never wait, never trap;
// "no" is a value (B5). The capture (last/count) is supervisor truth on
// BOTH backends: it records what was handed to the radio layer.
#include <string.h>

#include "hal/sr08_hal.h"
#include "supervisor/hid.h"
#include "supervisor/pairing.h"          // sup_pair_active: the window also presents HID
#include "supervisor/script_api_sup.h"   // sapi_raise_event: a transition wakes a parked guest

// The HR marker (spec §7): slots as DATA. A future non-HID emit channel
// (heart-rate measurement, custom notify) is a row here, not a rewrite.
// Every row is 2 because the report map was designed for the fixed-arity
// builtin (spec §2): 0 keyboard [mod, key], 1 consumer [usage LE],
// 2 mouse buttons [bits, pad], 3 mouse motion [dx, dy] (rel, signed).
static const uint8_t SLOT_LEN[SUP_HID_SLOTS] = { 2, 2, 2, 2 };

static struct {
    int32_t  ladder;                    // 0..3 (B3)
    uint32_t in_flight;
    uint8_t  last[SUP_HID_SLOTS][2];
    uint32_t count[SUP_HID_SLOTS];
    int32_t  evq[4];                    // B12: seeded inbound queue (drop-oldest)
    unsigned evq_head, evq_len;
    bool     armed;                     // 9.5: a HID guest is the active guest
    bool     hid_host_seen;             // the CURRENT link's peer engaged HID this armed session
    bool     present;                   // Task 10: last advertised-identity latch (HID vs console)
} h;

void sup_hid_init(void) { memset(&h, 0, sizeof h); }

int32_t sup_hid_ladder(void) { return h.ladder; }

void sup_hid_ladder_set(int32_t level)
{
    if (level < 0) level = 0;
    if (level > 3) level = 3;
    if (level < 3) h.in_flight = 0;     // link gone: nothing outstanding
    if (level != h.ladder) {
        if (h.armed && level >= 3) h.hid_host_seen = true;   // gated: console-era subscribes don't count
        if (level == 0) h.hid_host_seen = false;             // link died: nothing left to drop
        if (h.evq_len == 4u) { h.evq_head = (h.evq_head + 1u) % 4u; h.evq_len--; }
        h.evq[(h.evq_head + h.evq_len) % 4u] = level;   // drop-oldest queue
        h.evq_len++;
        sapi_raise_event();                  // a parked guest wakes for this
    }
    h.ladder = level;
}

int32_t sup_hid_event_poll(void)
{
    if (h.evq_len == 0) return -1;
    int32_t e = h.evq[h.evq_head];
    h.evq_head = (h.evq_head + 1u) % 4u;
    h.evq_len--;
    return e;
}

void sup_hid_event_drain(void) { h.evq_len = 0; }

void sup_hid_tx_done(void)
{
    if (h.in_flight > 0) h.in_flight--;
}

static bool emit(uint8_t slot, uint8_t a, uint8_t b)
{
    if (!sr08_hid_emit(slot, a, b)) return false;
    h.last[slot][0] = a;
    h.last[slot][1] = b;
    h.count[slot]++;
    h.in_flight++;
    return true;
}

bool sup_hid_send(uint8_t slot, uint8_t a, uint8_t b)
{
    if (slot >= SUP_HID_SLOTS) return false;       // belt; VM straps first
    if (h.ladder < 3) return false;                // not subscribed: a value
    if (h.in_flight >= SUP_HID_INFLIGHT_CAP) return false;   // B5 backpressure
    return emit(slot, a, b);
}

// B4: on any guest termination, no key stays down. Bypasses the cap —
// a release must always go out — but not the link gate (nothing to
// release if no host is listening).
void sup_hid_release_all(void)
{
    for (uint8_t s = 0; s < SUP_HID_SLOTS; s++) {
        if (h.last[s][0] == 0 && h.last[s][1] == 0) continue;
        if (h.ladder >= 3) (void)emit(s, 0, 0);
        else { h.last[s][0] = 0; h.last[s][1] = 0; }   // link gone: just forget
    }
}

void sup_hid_last(uint8_t slot, uint8_t out[2])
{
    for (uint8_t i = 0; i < SLOT_LEN[slot]; i++)   // the table's one live use
        out[i] = h.last[slot][i];
}

uint32_t sup_hid_count(uint8_t slot) { return h.count[slot]; }

// -- HID as an escapable MODE (9.5). A guest that calls a BLE builtin
// arms the grabbable HID identity; S6 reverts it and drops the host that
// engaged HID. `hid_host_seen` is scoped to "the CURRENT link's peer
// engaged HID during THIS armed session": the HID service is permanently
// in the GATT DB (9.6 changes only advertising) and macOS bluetoothd
// subscribes opportunistically during plain console sessions
// (hardware-reference §7a), so an unscoped flag would make a later disarm
// drop a benign console link. Set only when armed (ladder_set), captured
// at arm for a host that grabbed the ring first, cleared on link death.
// The advertised identity has TWO sources (Task 10): a HID guest is armed,
// OR the pairing window is open (so a host can pair as a keyboard). Present
// HID when either wants it; revert to console only when NEITHER does -- a
// closing window must never drop HID out from under a running script. The
// latch is idempotent, so this is safe to call every step.
static void reconcile_present(void)
{
    bool want = h.armed || sup_pair_active();
    if (want != h.present) {
        h.present = want;
        sr08_ble_hid_present(want);
    }
}

void sup_hid_reconcile(void) { reconcile_present(); }

void sup_hid_arm(void)
{
    if (h.armed) return;
    h.armed = true;
    h.hid_host_seen = (h.ladder >= 3);   // already-subscribed host: still a HID host
    reconcile_present();                 // present the grabbable HID identity
}

void sup_hid_disarm(void)
{
    if (!h.armed) return;                // non-HID guest: never touch the link
    h.armed = false;
    reconcile_present();                 // console again -- unless the window still wants HID
    if (h.hid_host_seen) sr08_ble_disconnect();   // a real HID host held it: drop it
    h.hid_host_seen = false;
}

bool sup_hid_armed(void) { return h.armed; }
