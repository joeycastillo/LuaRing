// pairing.c — see pairing.h. The window is a bounded span the host's
// accept/reject gate reads through sr08_pair_window_set; the passkey is
// display state, alternated in halves on the flash beat (spec 4d).
#include <stdio.h>

#include "hal/sr08_hal.h"
#include "supervisor/pairing.h"
#include "supervisor/script_api_sup.h"   // sapi_raise_event: a fresh key wakes the shell
#include "supervisor/tuning.h"

static struct {
    bool     active;
    uint32_t opened_at;
    bool     have_key;
    uint32_t key;                  // 0..999999, shown zero-padded
    uint32_t key_at;               // when the key was set (anchors the halves)
    bool     closed_pending;       // a close edge to report once (timeout OR done)
} pw;

void sup_pair_init(void)
{
    pw.active = false;
    pw.have_key = false;
    pw.closed_pending = false;
    sr08_pair_window_set(false);
}

void sup_pair_open(void)
{
    pw.active = true;
    pw.have_key = false;
    pw.closed_pending = false;
    pw.opened_at = sr08_now_ms();
    sr08_pair_window_set(true);
    sapi_raise_event();            // wake the shell to paint PAIr now, not next nap
}

static void close_window(void)
{
    pw.active = false;
    pw.have_key = false;
    pw.closed_pending = true;      // the supervisor restores the status on this edge
    sr08_pair_window_set(false);
}

// Reports the close edge ONCE, whichever way the window closed: the 60 s
// timeout here, or an external sup_pair_done() (a completed bond). Before
// the fix this only fired on timeout, so a successful pair left "PAIr" on
// the display forever (the window closed early; the timeout never came).
bool sup_pair_tick(uint32_t now_ms)
{
    if (pw.active && (uint32_t)(now_ms - pw.opened_at) >= SR08_PAIR_WINDOW_MS)
        close_window();
    if (pw.closed_pending) { pw.closed_pending = false; return true; }
    return false;
}

bool sup_pair_active(void) { return pw.active; }

void sup_pair_passkey(uint32_t key)
{
    if (!pw.active || key > 999999u) return;
    pw.key = key;
    pw.have_key = true;
    pw.key_at = sr08_now_ms();     // anchor the halves so the HIGH half shows first
    sapi_raise_event();            // wake the shell to show the halves now
}

void sup_pair_done(void) { if (pw.active) close_window(); }

// The five-digit panel shows a six-digit key as alternating halves on
// the shell flash beat: first three left-aligned, last three
// right-aligned — position encodes order (spec 4d; bench may retune).
// The beat counts from when the key was set (key_at), so the HIGH half
// (the first three digits) is always the first frame — anchoring to
// absolute time started on whichever half the beat phase happened to hit.
bool sup_pair_render(uint32_t now_ms, char out[6])
{
    if (!pw.active) return false;
    if (!pw.have_key) { snprintf(out, 6, "PAIr"); return true; }
    unsigned hi = pw.key / 1000u, lo = pw.key % 1000u;
    if (((uint32_t)(now_ms - pw.key_at) / SR08_SHELL_FLASH_MS) % 2u == 0u)
        snprintf(out, 6, "%03u", hi);
    else
        snprintf(out, 6, "  %03u", lo);
    return true;
}
