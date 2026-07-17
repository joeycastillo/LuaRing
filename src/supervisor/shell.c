// shell.c — the idle shell: supervisor UI in the guest slot (interim I2).
// Dark by default; tap wakes the status view for SR08_SHELL_WAKE_MS;
// long-press opens `run ?` when a blob is staged; tap there requests a
// re-run (the supervisor performs the swap AFTER this step returns — no
// reentrant guest swap). Renders through the script API (it is linked on
// both backends); reads supervisor state because it IS supervisor UI.
#include <stdbool.h>
#include <stdint.h>

#include "api/sr08_script_api.h"
#include "supervisor/shell.h"
#include "supervisor/supervisor.h"
#include "supervisor/tuning.h"
#include "supervisor/vm_guest.h"

typedef enum { SHELL_STATUS, SHELL_MODAL } shell_mode_t;

static shell_mode_t mode;
static bool         awake;
static uint32_t     woke_at;
static bool         rerun_request;

bool shell_take_rerun(void)
{
    bool r = rerun_request;
    rerun_request = false;
    return r;
}

static void render(void)
{
    script_show_text(mode == SHELL_MODAL ? "run ?" : supervisor_status_text());
}

static void shell_init(void)
{
    // Every arrival in the shell shows the news (boot READY, done, quit,
    // a fault): wake, render, arm the window.
    mode = SHELL_STATUS;
    awake = true;
    woke_at = script_millis();
    rerun_request = false;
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
        } else if (g == SCRIPT_GESTURE_LONG_TAP) {
            mode = (mode == SHELL_STATUS && vm_guest_ready())
                       ? SHELL_MODAL         // enter the modal
                       : SHELL_STATUS;       // back out (or nothing staged)
        } else if (mode == SHELL_MODAL) {
            rerun_request = true;            // the supervisor swaps after we return
            mode = SHELL_STATUS;
        }
        woke_at = now;                       // any input re-arms the window
    }

    if (awake && (uint32_t)(now - woke_at) >= SR08_SHELL_WAKE_MS) {
        awake = false;
        mode = SHELL_STATUS;
        script_display_power(false);
    }

    if (!awake) return GUEST_WAKE_ON_EVENT;
    render();
    return SR08_SHELL_WAKE_MS - (uint32_t)(now - woke_at);
}

const guest_vtable_t SHELL_GUEST = { shell_init, shell_step };
