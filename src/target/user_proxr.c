// user_proxr.c -- the supervisor's host on the ring (Phase 3b).
// ATC's display/menu code moved to sr08_hal_ring.c (the HAL owns the panel);
// this file is the BLE app glue: boot ordering, the supervisor pump, sleep
// and wake plumbing, SUOTA policy hooks.
//
// Boot-order rule (3b spec decision 5a): the supervisor arms via a delayed
// task-context timer after dev_config_complete, so advertising is always up
// before our code runs -- and never from app_on_init (docket #9: kernel
// timers registered there silently evaporate).
#include "rwip_config.h"
#include "gattc_task.h"
#include "gapc_task.h"
#include "user_periph_setup.h"
#include "wkupct_quadec.h"
#include "app_easy_msg_utils.h"
#include "gpio.h"
#include "app_security.h"
#include "app_easy_security.h"    // send_pairing_rsp, tk_exch (Task 10)
#include "app_mid.h"              // app_gapc_bond_cfm_* (reject path, Task 10)
#include "user_proxr.h"
#include "arch.h"
#include "arch_api.h"
#include "app_task.h"
#include "app_proxr.h"
#include "app_easy_timer.h"

#if (BLE_SUOTA_RECEIVER)
#include "app_suotar.h"
#endif

#if defined (CFG_SPI_FLASH_ENABLE)
#include "spi_flash.h"
#endif

#include "arch_console.h"

#include <string.h>

#include "app.h"                  // app_db_init (console-skip continuation)
#include "app_callback.h"         // CALLBACK_ARGS_0
#include "user_callback_config.h" // user_app_callbacks (static const per-TU)
#include "app_customs.h"          // app_custs1_create_db
#include "app_prf_perm_types.h"   // app_set_prf_srv_perm, SRV_PERM_* (A1 gates)
#include "custs1_task.h"          // CUSTS1_VAL_WRITE_IND / CUSTS1_VAL_NTF_REQ
#include "prf.h"                  // prf_get_task_from_id
#include "user_custs1_def.h"      // console attribute indices
#include "hid_hogpd.h"            // BLE arc B9 hogpd glue (routes HOGPD_* internally)

#include "hal/sr08_hal.h"
#include "supervisor/guest.h"
#include "supervisor/shell.h"
#include "supervisor/loader.h"
#include "supervisor/proto.h"
#include "supervisor/supervisor.h"
#include "supervisor/vm_guest.h"
#include "supervisor/pairing.h"   // sup_pair_passkey/done (Task 10 ceremony)
#include "sr08_hal_ring.h"

// ------------------------------------------------------- supervisor host --

static timer_hnd deadline_timer = EASY_TIMER_INVALID_TIMER;
static uint32_t  last_pump_ms;
static bool      supervisor_armed;

bool sr08_platform_breaker_clear(void) { return sr08_ring_breaker_clear(); }
uint32_t sr08_platform_raw_slots(void) { return sr08_ring_raw_slots(); }

static void healthy_cb(void)
{
    // 60 s of clean uptime: this boot wasn't a crash loop.
    sr08_ring_breaker_healthy();
}

static void deadline_cb(void)
{
    // Waking the chip is the whole job: the main loop runs, the pump steps.
    deadline_timer = EASY_TIMER_INVALID_TIMER;
}

static void pump(void)
{
    if (!supervisor_armed) return;
    uint32_t now = sr08_now_ms();
    if ((uint32_t)(now - last_pump_ms) < 10u) return;   // bounded cadence
    last_pump_ms = now;

    supervisor_step();

    // Re-arm the guest deadline as a kernel timer so display-off extended
    // sleep still wakes on schedule (app_easy_timer: 10 ms units; ceil).
    uint32_t ms = supervisor_ms_to_deadline();
    if (deadline_timer != EASY_TIMER_INVALID_TIMER) {
        app_easy_timer_cancel(deadline_timer);
        deadline_timer = EASY_TIMER_INVALID_TIMER;
    }
    if (ms != 0xFFFFFFFFu)
        deadline_timer = app_easy_timer(ms / 10u + 1u, deadline_cb);
}

arch_main_loop_callback_ret_t user_on_system_powered(void)
{
    pump();
    return GOTO_SLEEP;   // arch_api.h: sleep decision stays the SDK's
}

static void supervisor_arm_cb(void)
{
    supervisor_armed = true;
    sr08_hal_init();
    sr08_ring_touch_bootstrap();
    supervisor_init();
    arch_printf("supervisor armed\r\n");
}

void user_app_on_set_dev_config_complete(void)
{
    default_app_on_set_dev_config_complete();   // the advertising chain starts here

    // The healthy timer is UNCONDITIONAL: "60 s of clean uptime means this
    // boot wasn't a crash loop" holds whether or not the supervisor armed.
    // Scheduling it inside the arm path deadlocked the tripped state: no
    // supervisor -> no healthy timer, no console -> no breaker_clear, and
    // retained RAM survives both watchdog resets and SUOTA reflashes -- a
    // tripped ring could never heal short of battery death. Now it heals
    // after one quiet minute, and the next boot is a normal one.
    app_easy_timer(6000, healthy_cb);   // 60 s in 10 ms units

    if (!sr08_ring_breaker_tripped())
        app_easy_timer(200, supervisor_arm_cb); // 2 s: the radio comes first
    else
        arch_printf("breaker tripped: supervisor NOT armed\r\n");
    // Breaker tripped -> a plain advertising ring; SUOTA stays served, and
    // the healthy timer above un-trips it for the boot after next.
}

// ------------------------------------------------------- console service --

// The breaker-gated custs1 profile add, wired into cust_prf_funcs[]
// (user_custs1_def.c). Normal boot: a straight passthrough. Tripped breaker
// (or the canary build): the console is NOT added -- and because no GAPM
// command was sent, no GAPM_PROFILE_ADDED_IND will re-enter the db-init
// chain, so we reproduce that handler's continuation here verbatim
// (app_task.c:517-536: advance the chain; when done, go connectable and
// fire the db-init-complete callback that starts advertising).
void sr08_console_create_db(void)
{
#if defined(SR08_CONSOLE_FORCE_SKIP)
    bool add = false;   // canary image: prove the skip path on hardware
#else
    bool add = !sr08_ring_breaker_tripped();
#endif
    if (add)
    {
        app_custs1_create_db();
        return;
    }
    arch_printf("console SKIPPED (breaker/canary)\r\n");
    if (app_db_init())
    {
        ke_state_set(TASK_APP, APP_CONNECTABLE);
        CALLBACK_ARGS_0(user_app_callbacks.app_on_db_init_complete);
    }
}

// A4 rung 1: SAFE has no keyboard — the profile never enters the DB
// (structurally cannot type; immune to host HID-grabs). Same skipped-add
// continuation as the console's breaker gate above.
void sr08_hogpd_create_db(void)
{
    if (!sr08_safeboot_active())
    {
        hid_hogpd_create_db();
        return;
    }
    arch_printf("hogpd SKIPPED (SAFE)\r\n");
    if (app_db_init())
    {
        ke_state_set(TASK_APP, APP_CONNECTABLE);
        CALLBACK_ARGS_0(user_app_callbacks.app_on_db_init_complete);
    }
}

// One reply, chunked into <=20-byte notifications on CONSOLE_TX. Bounded:
// reply cap 128 + '\n' = 129 bytes -> at most 7 notify messages; custs1
// serializes them internally (CUSTS1_BUSY / KE_MSG_SAVED).
static void console_notify_reply(uint8_t conidx, const char *reply, uint16_t len)
{
    for (uint16_t off = 0; off < len; )
    {
        uint16_t n = (uint16_t)(len - off);
        if (n > SR08_CONSOLE_TX_MAX) n = SR08_CONSOLE_TX_MAX;

        struct custs1_val_ntf_ind_req *req = KE_MSG_ALLOC_DYN(CUSTS1_VAL_NTF_REQ,
                prf_get_task_from_id(TASK_ID_CUSTS1),
                TASK_APP,
                custs1_val_ntf_ind_req,
                n);
        req->conidx = conidx;
        req->notification = true;
        req->handle = SR08_CONSOLE_IDX_TX_VAL;
        req->length = n;
        memcpy(req->value, reply + off, n);
        KE_MSG_SEND(req);

        off = (uint16_t)(off + n);
    }
}

// A write to CONSOLE_RX is one verb line. NUL-terminate, hand it to the
// shared protocol layer (same verbs as the emulator's stdin), notify the
// reply back with a trailing newline as the frame delimiter.
static void console_on_write(const struct custs1_val_write_ind *ind)
{
    char line[SR08_CONSOLE_RX_MAX + 1];
    char reply[130];

    uint16_t n = ind->length;
    if (n > SR08_CONSOLE_RX_MAX) n = SR08_CONSOLE_RX_MAX;
    memcpy(line, ind->value, n);
    line[n] = '\0';

    sr08_proto_handle_line(line, reply, 128);

    uint16_t rlen = (uint16_t)strlen(reply);
    reply[rlen++] = '\n';

    console_notify_reply(ind->conidx, reply, rlen);
}

// ---------------------------------------------- bytecode stream (Phase 5) --
// BYTECODE_RX carries a compiled .rbc: a 12-byte "RBCP" prologue (total
// u32, crc u32, LE) then the raw blob, no other framing. When the declared
// total has arrived the blob is validated and mounted as the VM guest;
// the verdict notifies back on CONSOLE_TX ("OK push ready N" / "ERR ...").
// `run` stays a console verb — control, not bulk (P5-4 final form).

static uint32_t bstream_remaining;   // bytes still expected; 0 = idle
static uint32_t bstream_crc;

static uint32_t rd32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void bytecode_on_write(const struct custs1_val_write_ind *ind)
{
    char reply[96];
    reply[0] = '\0';

    if (bstream_remaining == 0) {
        if (ind->length == 12 && memcmp(ind->value, "RBCP", 4) == 0) {
            uint32_t total = rd32le(ind->value + 4);
            bstream_crc    = rd32le(ind->value + 8);
            // Never restage under a running VM: the staging buffer IS
            // its code. Hand the ring back to the shell first.
            if (supervisor_active_guest() == &VM_GUEST)
                supervisor_set_guest(&SHELL_GUEST);
            if (loader_begin(total))
                bstream_remaining = total;   // silent until complete
            else
                snprintf(reply, sizeof reply, "ERR push begin (max %u)",
                         (unsigned)LOADER_MAX);
        } else {
            snprintf(reply, sizeof reply,
                     "ERR push expects the 12-byte RBCP prologue");
        }
    } else if (!loader_chunk(ind->value, ind->length)) {
        bstream_remaining = 0;
        snprintf(reply, sizeof reply, "ERR push chunk past the declared total");
    } else {
        bstream_remaining -= ind->length;   // loader_chunk bounded it
        if (bstream_remaining == 0) {
            const uint8_t *blob;
            size_t len;
            const char *err = "?";
            if (!loader_end(bstream_crc, &blob, &len))
                snprintf(reply, sizeof reply, "ERR push CRC mismatch");
            else if (!vm_guest_load(blob, len, &err))
                snprintf(reply, sizeof reply, "ERR push bad blob (%s)", err);
            else
                snprintf(reply, sizeof reply, "OK push ready %u", (unsigned)len);
        }
    }

    if (reply[0] != '\0') {
        uint16_t rlen = (uint16_t)strlen(reply);
        reply[rlen++] = '\n';
        console_notify_reply(ind->conidx, reply, rlen);
    }
}

// ------------------------------------------------------------- BLE glue --

static void app_wakeup_cb(void)
{
    // If state is not idle, ignore the message
    if (ke_state_get(TASK_APP) == APP_CONNECTABLE)
    {
        // 9.6 trapdoor: route through the one adv-start seam so the
        // latched HID/console identity is re-applied (never the raw
        // default_advertise_operation, which rebuilds from the console macro).
        hid_hogpd_advertise_operation();
    }
}

void user_app_on_init(void)
{
    // The strike comes FIRST -- before the GATT database is built -- so a
    // crash loop anywhere in boot counts toward the breaker, not just
    // supervisor wedges. Cleared by 60 s of clean uptime (healthy_cb).
    sr08_ring_breaker_boot_strike();
    sr08_ring_safeboot_latch();   // A5: consume the SAFE mark before anything reads it
    default_app_on_init();
    // A1: the gate is a boot decision, set AFTER default_app_on_init —
    // whose prf_init_srv_perm() resets the whole permission array to
    // ENABLE (app_default_handlers.c:164; found on the bench: setting the
    // gates before it left the ring wide open). The GATT DB is built much
    // later (post-set_dev_config), so this is still in time. Rung 2
    // (normal): every service requires an encrypted link — UNAUTH, Level
    // 2, the macOS HID-attach floor; MITM is enforced at the pairing
    // window (A2), not here. Rungs 0 (tripped) and 1 (SAFE): ENABLE — the
    // unencrypted recovery/service surface, today's proven flash path.
    {
        bool open = sr08_safeboot_active() || sr08_ring_breaker_tripped();
        app_prf_srv_perm_t p = open ? SRV_PERM_ENABLE : SRV_PERM_UNAUTH;
        app_set_prf_srv_perm(TASK_ID_CUSTS1, p);
        app_set_prf_srv_perm(TASK_ID_SUOTAR, p);
        app_set_prf_srv_perm(TASK_ID_BASS,   p);
        app_set_prf_srv_perm(TASK_ID_HOGPD,  SRV_PERM_UNAUTH); // absent at rungs 0/1 (Task 6)
    }
    arch_printf("Booted now\r\n");
}

void app_button_enable(void)
{
    app_easy_wakeup_set(app_wakeup_cb);
    sr08_ring_touch_bootstrap();   // the HAL owns the pad (invariant 3)
}

#if (BLE_SUOTA_RECEIVER)
void on_suotar_status_change(const uint8_t suotar_event)
{
    arch_printf("BLE on_suotar_status_change %u\r\n", suotar_event);
#if (!SUOTAR_SPI_DISABLE)
    uint8_t dev_id;

    // Release the SPI flash memory from power down
    spi_flash_release_from_power_down();

    // Try to auto-detect the SPI flash memory
    spi_flash_auto_detect(&dev_id);

    // Disable the SPI flash memory protection (unprotect all sectors)
    spi_flash_configure_memory_protection(SPI_FLASH_MEM_PROT_NONE);

    if(suotar_event == SUOTAR_START)
    {
        // docket #8: the panel is off for the whole transfer, whatever the
        // script wants; its intent is latched and restored at SUOTAR_END.
        sr08_ring_ota_lock(true);
    }
    if (suotar_event == SUOTAR_END)
    {
        // Power down the SPI flash memory
        spi_flash_power_down();
        sr08_ring_ota_lock(false);
    }
#endif
}
#endif

void user_app_on_disconnect(struct gapc_disconnect_ind const *param)
{
    arch_printf("BLE Disconnected\r\n");
    bstream_remaining = 0;   // a half-open bytecode stream must not
                             // swallow the next session's prologue
    hid_hogpd_disconnected();   // BLE arc B9: link gone -> ladder 0
    default_app_on_disconnect(NULL);

#if (BLE_BATT_SERVER)
    app_batt_poll_stop();
#endif

#if (BLE_SUOTA_RECEIVER)
    // Issue a platform reset when it is requested by the suotar procedure
    if (suota_state.reboot_requested)
    {
        // Reboot request will be served
        suota_state.reboot_requested = 0;

        // Platform reset
        platform_reset(RESET_AFTER_SUOTA_UPDATE);
    }
#endif
}

void user_app_on_connect(uint8_t conidx, struct gapc_connection_req_ind const *param)
{
    default_app_on_connection(conidx, param);
    arch_printf("BLE Connected\r\n");
#if (BLE_APP_SEC)
    // Request security ONLY while the pairing window is open (2026-07-18
    // bench). The window presents HID, and macOS's bluetoothd grabs an
    // advertising keyboard the instant it sees one -- but with no security
    // request that grab never becomes a pairing (it just holds the slot).
    // Asking for security here turns the grab into the normal passkey
    // pairing. Outside the window we stay silent (DEF_SEC_REQ_NEVER), so the
    // SUOTA/console link is never disturbed -- the ON_CONNECT lesson.
    if (sr08_ring_pair_window())
        app_easy_security_request(conidx);
#endif
}

#if (BLE_APP_SEC)
// ---- Task 10: the SMP ceremony. Trust has NO script surface (spec). -----

// B7 (profile-agnostic window): a NEW bond is accepted ONLY inside the
// pairing window (sr08_ring_pair_window) -- the ring is not promiscuous.
// Bonded RE-encryption on reconnect is never gated here (that is a known
// peer, handled by the stack + encrypt_ind below).
void user_on_pairing_request(uint8_t conidx, struct gapc_bond_req_ind const *param)
{
    if (sr08_ring_pair_window()) {
        app_easy_security_send_pairing_rsp(conidx, param);
    } else {
        // Window shut: refuse. A fresh GAPC_BOND_CFM (not the easy-security
        // retained one, which only send_pairing_rsp clears) with accept=0.
        struct gapc_bond_cfm *cfm = app_gapc_bond_cfm_pairing_rsp_msg_create(conidx);
        cfm->accept = false;
        app_gapc_bond_cfm_msg_send(cfm);
    }
}

// DisplayOnly TK exchange: generate the 6-digit passkey, show it on the
// ring (sup_pair_passkey -> the shell's alternating halves), and hand the
// SAME value to the stack. app_sec_gen_tk() yields 100000..999999.
void user_on_tk_exch(uint8_t conidx, struct gapc_bond_req_ind const *param)
{
    if (param->data.tk_type == GAP_TK_DISPLAY) {
        uint32_t passkey = app_sec_gen_tk();
        sup_pair_passkey(passkey);
        app_easy_security_tk_exch(conidx, (uint8_t *)&passkey, sizeof(passkey), true);
    } else {
        // A2: no display path means the negotiation fell to Just Works —
        // an unauthenticated key. This ring only mints MITM-protected
        // bonds, so refuse and let the host surface the failure. (The
        // UNAUTH *gates* say Level 2 suffices to talk to an existing
        // bond; the *window* says only authenticated bonds get made.
        // Two different knobs — amendment A1 vs A2.)
        uint32_t passkey = 0;
        app_easy_security_tk_exch(conidx, (uint8_t *)&passkey, sizeof(passkey), false);
    }
}

// Fresh bond concluded: show a done-class confirmation and close the
// window. The status is set BEFORE the close so the supervisor's window-
// close restore (which only rewrites "PAIr") leaves "done" standing.
// encrypt_ind stays message-less, so bonded RE-connects don't flash it.
void user_on_pairing_succeeded(uint8_t conidx)
{
    supervisor_status_set("done", SR08_LIGHT_OK);
    sup_pair_done();
}

// Link encrypted (a fresh pair, or a bonded reconnect with no passkey
// shown): close the ceremony and raise the ladder base to 2 (encrypted).
void user_on_encrypt_ind(uint8_t conidx, uint8_t auth_lvl)
{
    sup_pair_done();
    hid_hogpd_encrypted();
}

// Reconnect re-encryption (X1 zombie-hold fix, 2026-07-19). The peer asks
// the ring to encrypt with a previously-minted bond; with this callback
// NULL the SDK sends NO GAPC_ENCRYPT_CFM at all, and the host waits
// forever mid-setup: system-connected but no HID, CoreBluetooth clients
// can't attach, the hold flaps. Serve the single RAM bond instead. For
// legacy requests EDIV/RAND name the key, so they must match. For LESC
// (ediv==0, rand==0) possession is the proof: the link layer fails the
// session-key check for a peer that doesn't hold this LTK, so with
// exactly one bond, accept-if-present is sound — deliberately NO peer-
// address match, because macOS connects from a rotating RPA and resolving
// it would need the bdb/IRK machinery this design doesn't carry.
void user_on_encrypt_req_ind(uint8_t conidx, struct gapc_encrypt_req_ind const *param)
{
    const struct app_sec_bond_data_env_tag *b = &app_sec_env[conidx];
    const uint8_t zeros[RAND_NB_LEN] = {0};
    bool ok;

    if (app_env[conidx].pairing_in_progress) {
        // Phase-3 encryption of an in-flight pairing (legacy STK path);
        // semantics copied from default_app_on_encrypt_req_ind.
        ok = (b->valid_keys & LTK_PRESENT) && (param->ediv == 0)
             && (memcmp(param->rand_nb.nb, zeros, RAND_NB_LEN) == 0);
    } else if (!(b->valid_keys & LTK_PRESENT)) {
        ok = false;                       // no bond: refuse, host re-pairs
    } else if (param->ediv != 0) {
        ok = (param->ediv == b->ltk.ediv) // legacy bond: request names key
             && (memcmp(param->rand_nb.nb, b->ltk.randnb.nb, RAND_NB_LEN) == 0);
    } else {
        ok = true;                        // LESC bond: LL proves possession
    }

    if (ok)
        app_easy_security_accept_encryption(conidx);
    else
        app_easy_security_reject_encryption(conidx);
}
#endif // (BLE_APP_SEC)

void app_advertise_complete(const uint8_t status)
{
    if ((status == GAP_ERR_NO_ERROR) || (status == GAP_ERR_CANCELED))
    {

    }

    if (status == GAP_ERR_CANCELED)
    {
        arch_ble_ext_wakeup_on();
        app_button_enable();
    }
}

void user_catch_rest_hndl(ke_msg_id_t const msgid,
                          void const *param,
                          ke_task_id_t const dest_id,
                          ke_task_id_t const src_id)
{
    switch(msgid)
    {
        case GATTC_EVENT_REQ_IND:
        {
            // Confirm unhandled indication to avoid GATT timeout
            struct gattc_event_ind const *ind = (struct gattc_event_ind const *) param;
            struct gattc_event_cfm *cfm = KE_MSG_ALLOC(GATTC_EVENT_CFM, src_id, dest_id, gattc_event_cfm);
            cfm->handle = ind->handle;
            KE_MSG_SEND(cfm);
        } break;

        case CUSTS1_VAL_WRITE_IND:
        {
            // .handle is the att-table INDEX (custs1_task.c). CCC writes
            // arrive here too; only CONSOLE_RX carries verbs.
            struct custs1_val_write_ind const *ind =
                (struct custs1_val_write_ind const *) param;
            if (ind->handle == SR08_CONSOLE_IDX_RX_VAL)
                console_on_write(ind);
            else if (ind->handle == SR08_CONSOLE_IDX_BC_VAL)
                bytecode_on_write(ind);
        } break;

        default:
            // BLE arc B9: HOGPD_* (report map read, tx done, ntf-cfg,
            // proto mode) route to the hid glue; it ignores everything else.
            hid_hogpd_handle_msg(msgid, param);
            break;
    }
}
