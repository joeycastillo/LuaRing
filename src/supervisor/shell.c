// shell.c — the idle shell: supervisor UI in the guest slot (interim I2).
// Dark by default; tap wakes the status view for SR08_SHELL_WAKE_MS;
// long-press opens `run ?` when a blob is staged; tap there requests a
// re-run (the supervisor performs the swap AFTER this step returns — no
// reentrant guest swap). Renders through the script API (it is linked on
// both backends); reads supervisor state because it IS supervisor UI.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "api/sr08_script_api.h"
#include "supervisor/pairing.h"
#include "supervisor/shell.h"
#include "supervisor/supervisor.h"
#include "supervisor/tuning.h"
#include "supervisor/vm_guest.h"

typedef enum { SHELL_STATUS, SHELL_MODAL } shell_mode_t;

static shell_mode_t mode;
static bool         awake;
static uint32_t     woke_at;
static bool         rerun_request;
static uint8_t      page;           // 0 = run ?, 1 = PAIr?, 2 = boot?, 3 = SAFE?, 4 = batt readout
static bool         pair_request;
static bool         reboot_request;  // carousel boot? -> sr08_reboot (bench guardrail)
static bool         safeboot_request;   // carousel SAFE? -> arm + reboot (A5)
static bool         pair_shown;      // ceremony was on last step (falling-edge wake)

#define SHELL_PAGES 5u
#define SHELL_PAGE_BATT 4u

// Advance the carousel, skipping run ? (page 0) when no blob is staged.
static uint8_t next_page(uint8_t p)
{
    p = (uint8_t)((p + 1u) % SHELL_PAGES);
    if (p == 0 && !vm_guest_ready()) p = 1;
    return p;
}

bool shell_take_rerun(void)
{
    bool r = rerun_request;
    rerun_request = false;
    return r;
}

bool shell_take_pair(void)
{
    bool r = pair_request;
    pair_request = false;
    return r;
}

bool shell_take_reboot(void)
{
    bool r = reboot_request;
    reboot_request = false;
    return r;
}

bool shell_take_safeboot(void)
{
    bool r = safeboot_request;
    safeboot_request = false;
    return r;
}

// A fault with a known source line alternates name <-> "L <line>" on the
// flash beat (interim §4): triage on the finger, diagnosis on the console.
static bool alternating(void)
{
    return mode == SHELL_STATUS &&
           supervisor_status_light() == SR08_LIGHT_FAULT &&
           supervisor_status_line() != 0;
}

static void render(void)
{
    if (mode == SHELL_MODAL) {
        if (page == SHELL_PAGE_BATT) {
            // Live readout, not a question. The font has no decimal
            // point; segment-D underscore stands in ("4_02V").
            char buf[6];
            unsigned cv = (script_battery_mv() + 5u) / 10u;
            snprintf(buf, sizeof buf, "%u_%02uV", cv / 100u, cv % 100u);
            script_show_text(buf);
            return;
        }
        static const char *labels[] = { "run ?", "PAIr?", "boot?", "SAFE?" };
        script_show_text(labels[page]);
        return;
    }
    // B7 overlay: the ceremony owns the text while the window is open.
    char pbuf[6];
    if (mode == SHELL_STATUS && sup_pair_render(script_millis(), pbuf)) {
        script_show_text(pbuf);
        return;
    }
    if (alternating() && (script_millis() / SR08_SHELL_FLASH_MS) % 2u) {
        char buf[6];
        uint16_t line = supervisor_status_line();
        snprintf(buf, sizeof buf, line <= 999u ? "L %u" : "L%u", (unsigned)line);
        script_show_text(buf);
        return;
    }
    script_show_text(supervisor_status_text());
}

static void shell_init(void)
{
    // Every arrival in the shell shows the news (boot READY, done, quit,
    // a fault): wake, render, arm the window.
    mode = SHELL_STATUS;
    awake = true;
    woke_at = script_millis();
    rerun_request = false;
    page = 0;
    pair_request = false;
    reboot_request = false;
    safeboot_request = false;
    pair_shown = false;
    script_display_power(true);
    render();
}

static uint32_t shell_step(void)
{
    uint32_t now = script_millis();

    script_gesture_t g;
    while (script_poll_gesture(&g)) {
        if (!awake) {
            awake = true;                    // wake consumes the gesture
            mode = SHELL_STATUS;
            script_display_power(true);
        } else if (mode == SHELL_STATUS) {
            if (g == SCRIPT_GESTURE_LONG_TAP) {
                mode = SHELL_MODAL;          // B8: long-press is the door...
                page = vm_guest_ready() ? 0 : 1;
            }
        } else if (g == SCRIPT_GESTURE_LONG_TAP) {
            if (page == 0)      rerun_request = true;   // ...and the commit.
            else if (page == 1) pair_request = true;
            else if (page == 2) reboot_request = true;  // boot?: the clean-slate escape
            else if (page == 3) safeboot_request = true; // SAFE?: rung 1, one boot's worth
            // batt: a readout, not a question — dismiss commits nothing.
            mode = SHELL_STATUS;
        } else {
            // tap advances, wrapping; run ? is skipped when no blob is staged.
            page = next_page(page);
        }
        woke_at = now;                       // any input re-arms the window
    }

    // B7: the ceremony holds the display awake while its window is open,
    // and on the falling edge (timeout or bond concluded) re-arms the wake
    // so the shell shows the news (READY) rather than snapping to black on
    // a stale passkey frame.
    if (sup_pair_active()) {
        woke_at = now;
        pair_shown = true;
    } else if (pair_shown) {
        pair_shown = false;
        awake = true;
        woke_at = now;
    }

    if (awake && (uint32_t)(now - woke_at) >= SR08_SHELL_WAKE_MS) {
        awake = false;
        mode = SHELL_STATUS;
        script_display_power(false);
    }

    if (!awake) return GUEST_WAKE_ON_EVENT;
    render();
    uint32_t nap = SR08_SHELL_WAKE_MS - (uint32_t)(now - woke_at);
    if (alternating() || sup_pair_active() ||
        (mode == SHELL_MODAL && page == SHELL_PAGE_BATT)) {
        uint32_t to_beat = SR08_SHELL_FLASH_MS - now % SR08_SHELL_FLASH_MS;
        if (to_beat < nap) nap = to_beat;
    }
    return nap;
}

const guest_vtable_t SHELL_GUEST = { shell_init, shell_step };
