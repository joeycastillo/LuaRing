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
} pw;

void sup_pair_init(void)
{
    pw.active = false;
    pw.have_key = false;
    sr08_pair_window_set(false);
}

void sup_pair_open(void)
{
    pw.active = true;
    pw.have_key = false;
    pw.opened_at = sr08_now_ms();
    sr08_pair_window_set(true);
}

static void close_window(void)
{
    pw.active = false;
    pw.have_key = false;
    sr08_pair_window_set(false);
}

bool sup_pair_tick(uint32_t now_ms)
{
    if (!pw.active) return false;
    if ((uint32_t)(now_ms - pw.opened_at) < SR08_PAIR_WINDOW_MS) return false;
    close_window();
    return true;
}

bool sup_pair_active(void) { return pw.active; }

void sup_pair_passkey(uint32_t key)
{
    if (!pw.active || key > 999999u) return;
    pw.key = key;
    pw.have_key = true;
    sapi_raise_event();            // wake the shell to show the halves now
}

void sup_pair_done(void) { if (pw.active) close_window(); }

// The five-digit panel shows a six-digit key as alternating halves on
// the shell flash beat: first three left-aligned, last three
// right-aligned — position encodes order (spec 4d; bench may retune).
bool sup_pair_render(uint32_t now_ms, char out[6])
{
    if (!pw.active) return false;
    if (!pw.have_key) { snprintf(out, 6, "PAIr"); return true; }
    unsigned hi = pw.key / 1000u, lo = pw.key % 1000u;
    if ((now_ms / SR08_SHELL_FLASH_MS) % 2u == 0u)
        snprintf(out, 6, "%03u", hi);
    else
        snprintf(out, 6, "  %03u", lo);
    return true;
}
