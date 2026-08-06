// hid_hogpd.c — the app-glue the SDK doesn't ship for its own hogpd
// profile (census §3a). Mirrors app_customs.c / app_bass.c for the GAPM
// profile-add and enable; serves the report map on demand; turns the
// vendored HID stack into the HAL's one emit port (sr08_hid_emit). The
// portable sup_hid gates sit ABOVE this file (B2/B9).
#include <string.h>

#include "rwip_config.h"          // TASK_ID_HOGPD
#include "gap.h"                  // GAP_ERR_NO_ERROR
#include "gapm_task.h"            // gapm_profile_task_add_cmd, GAPM_PROFILE_TASK_ADD
#include "hogp_common.h"         // hids_hid_info, HIDS_* flags
#include "hogpd.h"
#include "hogpd_task.h"
#include "app.h"                  // TASK_APP
#include "app_task.h"             // APP_CONNECTABLE, ke_state_get (9.6 trapdoor)
#include "app_easy_gap.h"         // adv get_active/start, update_adv_data, disconnect
#include "app_default_handlers.h" // default_advertise_operation
#include "app_prf_perm_types.h"   // get_user_prf_srv_perm
#include "prf.h"                  // prf_get_task_from_id
#include "ke_msg.h"

#include "user_config.h"          // ADV_IMAGE_*, USER_ADVERTISE_SCAN_RESPONSE_DATA
#include "hal/sr08_hal.h"
#include "supervisor/hid.h"
#include "hid_hogpd.h"

// The B3 report map: 2-byte reports throughout so the script builtin
// stays fixed-arity (spec §2). Slot 0 = keyboard [modifiers, keycode]
// (report ID 1); slot 1 = consumer [usage lo, usage hi] (report ID 2);
// slots 2/3 = mouse, split across two reports to keep the arity — ID 3
// carries the buttons (3 bits + 13 pad), ID 4 carries relative X/Y.
// Split button/motion reports are legal HID (fields absent from a report
// keep their last state), but "the host's mouse driver merges them" is a
// peer-behavior claim — bench-verify per the experiment discipline.
static const uint8_t REPORT_MAP[] = {
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x06,       // Usage (Keyboard)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x01,       //   Report ID 1
    0x05, 0x07,       //   Usage Page (Keyboard/Keypad)
    0x19, 0xE0,       //   Usage Min (LeftControl)
    0x29, 0xE7,       //   Usage Max (RightGUI)
    0x15, 0x00,       //   Logical Min 0
    0x25, 0x01,       //   Logical Max 1
    0x75, 0x01,       //   Report Size 1
    0x95, 0x08,       //   Report Count 8
    0x81, 0x02,       //   Input (Data,Var,Abs)   -- modifier bitmap
    0x05, 0x07,       //   Usage Page (Keyboard/Keypad)
    0x19, 0x00,       //   Usage Min 0
    0x29, 0x65,       //   Usage Max 0x65
    0x15, 0x00,       //   Logical Min 0
    0x25, 0x65,       //   Logical Max 0x65
    0x75, 0x08,       //   Report Size 8
    0x95, 0x01,       //   Report Count 1
    0x81, 0x00,       //   Input (Data,Array)     -- one keycode
    0xC0,             // End Collection
    0x05, 0x0C,       // Usage Page (Consumer)
    0x09, 0x01,       // Usage (Consumer Control)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x02,       //   Report ID 2
    0x19, 0x00,       //   Usage Min 0
    0x2A, 0x3C, 0x02, //   Usage Max 0x23C
    0x15, 0x00,       //   Logical Min 0
    0x26, 0x3C, 0x02, //   Logical Max 0x23C
    0x75, 0x10,       //   Report Size 16
    0x95, 0x01,       //   Report Count 1
    0x81, 0x00,       //   Input (Data,Array)     -- one usage, LE
    0xC0,             // End Collection
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x02,       // Usage (Mouse)
    0xA1, 0x01,       // Collection (Application)
    0x09, 0x01,       //   Usage (Pointer)
    0xA1, 0x00,       //   Collection (Physical)
    0x85, 0x03,       //     Report ID 3          -- slot 2: buttons
    0x05, 0x09,       //     Usage Page (Button)
    0x19, 0x01,       //     Usage Min (Button 1)
    0x29, 0x03,       //     Usage Max (Button 3)
    0x15, 0x00,       //     Logical Min 0
    0x25, 0x01,       //     Logical Max 1
    0x75, 0x01,       //     Report Size 1
    0x95, 0x03,       //     Report Count 3
    0x81, 0x02,       //     Input (Data,Var,Abs)   -- L/R/M bits
    0x75, 0x0D,       //     Report Size 13
    0x95, 0x01,       //     Report Count 1
    0x81, 0x01,       //     Input (Const)          -- pad to the 2-byte arity
    0x85, 0x04,       //     Report ID 4          -- slot 3: motion
    0x05, 0x01,       //     Usage Page (Generic Desktop)
    0x09, 0x30,       //     Usage (X)
    0x09, 0x31,       //     Usage (Y)
    0x15, 0x81,       //     Logical Min -127
    0x25, 0x7F,       //     Logical Max 127
    0x75, 0x08,       //     Report Size 8
    0x95, 0x02,       //     Report Count 2
    0x81, 0x06,       //     Input (Data,Var,Rel)   -- [dx, dy]
    0xC0,             //   End Collection
    0xC0,             // End Collection
};

static uint8_t s_conidx;
static bool    s_connected;
static uint8_t s_base = 1;   // Task 10: connected-link base level (1 plain, 2 encrypted)

// -- DB creation: mirror app_customs.c's GAPM_PROFILE_TASK_ADD_CMD. The
// framework calls this from the app_db_init walk (user_prf_funcs entry).
void hid_hogpd_create_db(void)
{
    struct hogpd_db_cfg *db_cfg;
    struct gapm_profile_task_add_cmd *req =
        KE_MSG_ALLOC_DYN(GAPM_PROFILE_TASK_ADD_CMD, TASK_GAPM, TASK_APP,
                         gapm_profile_task_add_cmd, sizeof(struct hogpd_db_cfg));

    req->operation   = GAPM_PROFILE_TASK_ADD;
    // NOTE (2026-07-18): SRV_PERM_AUTH here (Apple's encrypted-HID rule) made
    // macOS try to pair on EVERY connection to attach the keyboard, which the
    // windowed pairing rejects -> console/SUOTA drop and the ring can't be
    // reflashed. Reverted to the default while the HID-attach-without-breaking-
    // console problem gets a real design pass. Keystrokes won't route until
    // then; flashability comes first.
    req->sec_lvl     = get_user_prf_srv_perm(TASK_ID_HOGPD);
    req->prf_task_id = TASK_ID_HOGPD;
    req->app_task    = TASK_APP;
    req->start_hdl   = 0;

    db_cfg = (struct hogpd_db_cfg *) req->param;
    memset(db_cfg, 0, sizeof(struct hogpd_db_cfg));
    db_cfg->hids_nb = 1;
    db_cfg->cfg[0].svc_features       = HOGPD_CFG_PROTO_MODE;
    db_cfg->cfg[0].report_nb          = 4;
    db_cfg->cfg[0].report_char_cfg[0] = HOGPD_CFG_REPORT_IN;   // slot 0 keyboard
    db_cfg->cfg[0].report_char_cfg[1] = HOGPD_CFG_REPORT_IN;   // slot 1 consumer
    db_cfg->cfg[0].report_char_cfg[2] = HOGPD_CFG_REPORT_IN;   // slot 2 mouse buttons
    db_cfg->cfg[0].report_char_cfg[3] = HOGPD_CFG_REPORT_IN;   // slot 3 mouse motion
    db_cfg->cfg[0].report_id[0]       = 1;
    db_cfg->cfg[0].report_id[1]       = 2;
    db_cfg->cfg[0].report_id[2]       = 3;
    db_cfg->cfg[0].report_id[3]       = 4;
    db_cfg->cfg[0].hid_info.bcdHID       = 0x0111;
    db_cfg->cfg[0].hid_info.bCountryCode = 0;
    db_cfg->cfg[0].hid_info.flags        = HIDS_REMOTE_WAKE_CAPABLE;   // 9.6: NOT normally connectable

    KE_MSG_SEND(req);
}

// -- Enable on connect: the framework calls this via app_prf_enable.
void hid_hogpd_enable(uint8_t conidx)
{
    if (sr08_safeboot_active()) return;   // A4: no profile in the DB — nothing to enable
    s_conidx    = conidx;
    s_connected = true;
    s_base      = 1;         // fresh link: plain until encrypt_ind bumps it
    sup_hid_ladder_set(1);   // connected; encryption (Task 10) -> 2, subscribe -> 3

    struct hogpd_enable_req *req =
        KE_MSG_ALLOC(HOGPD_ENABLE_REQ, prf_get_task_from_id(TASK_ID_HOGPD),
                     TASK_APP, hogpd_enable_req);
    req->conidx     = conidx;
    req->ntf_cfg[0] = 0;
    KE_MSG_SEND(req);
}

void hid_hogpd_disconnected(void)
{
    s_connected = false;
    s_base      = 1;         // next link starts plain
    sup_hid_ladder_set(0);
}

// Task 10: the link encrypted. Raise the base level so an unsubscribe
// while encrypted drops to 2 (not 1), and bump the ladder now.
void hid_hogpd_encrypted(void)
{
    s_base = 2;
    sup_hid_ladder_set(2);
}

// -- 9.6 trapdoor: dynamic identity + supervisor-issued disconnect. -----
static bool s_hid_present;   // the trapdoor latch (9.5 contract)

// The one adv-START seam: .default_operation_adv and app_wakeup_cb both
// come through here. Every start rebuilds the retained cmd from the
// static console macro (the SDK frees it after each send, app.c:826), so
// the armed HID identity must be re-applied before every send -- a live
// adv-data update alone can't survive the restart that follows the
// pushing CLI's disconnect.
void hid_hogpd_advertise_operation(void)
{
    if (s_hid_present) {
        struct gapm_start_advertise_cmd *cmd = app_easy_gap_undirected_advertise_get_active();
        cmd->info.host.adv_data_len = ADV_IMAGE_HID_LEN;
        memcpy(cmd->info.host.adv_data, ADV_IMAGE_HID, ADV_IMAGE_HID_LEN);
    }
    default_advertise_operation();   // DEF_ADV_FOREVER: sends the (patched) retained cmd
}

void sr08_ble_hid_present(bool on)
{
    if (sr08_safeboot_active()) return;   // A4: SAFE never advertises a keyboard
    if (s_hid_present == on) return;
    s_hid_present = on;
    // Best-effort live swap for the while-advertising case (rerun-modal
    // arm; disarm with no host on the link). While CONNECTED there is no
    // adv operation -- the command completes as an ignored error and the
    // latch lands at the next adv start via the wrapper above.
    if (ke_state_get(TASK_APP) == APP_CONNECTABLE) {
        app_easy_gap_update_adv_data(
            (const uint8_t *)(on ? ADV_IMAGE_HID : ADV_IMAGE_CONSOLE),
            on ? ADV_IMAGE_HID_LEN : ADV_IMAGE_CONSOLE_LEN,
            (const uint8_t *)USER_ADVERTISE_SCAN_RESPONSE_DATA,
            USER_ADVERTISE_SCAN_RESPONSE_DATA_LEN);
    }
}

void sr08_ble_disconnect(void)
{
    if (!s_connected) return;   // spurious call while idle: a no-op
    app_easy_gap_disconnect(s_conidx);
}

// -- The HAL emit port (B9): hand one 2-byte report to hogpd as a
// notification. false = no link; the supervisor's ladder/cap gates sit
// ABOVE this call (sup_hid_send). Never blocks.
bool sr08_hid_emit(uint8_t slot, uint8_t a, uint8_t b)
{
    if (!s_connected || slot > 3) return false;
    struct hogpd_report_upd_req *req =
        KE_MSG_ALLOC_DYN(HOGPD_REPORT_UPD_REQ, prf_get_task_from_id(TASK_ID_HOGPD),
                         TASK_APP, hogpd_report_upd_req, 2);
    req->conidx        = s_conidx;
    req->report.hid_idx = 0;
    req->report.type    = HOGPD_REPORT;
    req->report.length  = 2;
    req->report.idx     = slot;      // report instance = slot (kbd, consumer, mbtn, mmove)
    req->report.value[0] = a;
    req->report.value[1] = b;
    KE_MSG_SEND(req);
    return true;
}

// Answer a report read: the report map, or a live input report (zeros --
// sup_hid holds the truth, and hosts learn state from notifications, not
// reads). idx/type/hid_idx echo the request.
static void answer_report_read(const struct hogpd_report_req_ind *ind)
{
    uint16_t len = (ind->report.type == HOGPD_REPORT_MAP) ? (uint16_t)sizeof REPORT_MAP : 2u;
    struct hogpd_report_cfm *cfm =
        KE_MSG_ALLOC_DYN(HOGPD_REPORT_CFM, prf_get_task_from_id(TASK_ID_HOGPD),
                         TASK_APP, hogpd_report_cfm, len);
    cfm->conidx        = ind->conidx;
    cfm->operation     = HOGPD_OP_REPORT_READ;
    cfm->status        = GAP_ERR_NO_ERROR;
    cfm->report.hid_idx = ind->report.hid_idx;
    cfm->report.type    = ind->report.type;
    cfm->report.idx     = ind->report.idx;
    cfm->report.length  = len;
    if (ind->report.type == HOGPD_REPORT_MAP)
        memcpy(cfm->report.value, REPORT_MAP, sizeof REPORT_MAP);
    else
        memset(cfm->report.value, 0, len);
    KE_MSG_SEND(cfm);
}

// -- Route HOGPD_* from the catch-rest handler. true = consumed.
bool hid_hogpd_handle_msg(uint16_t msgid, const void *param)
{
    switch (msgid) {
    case HOGPD_REPORT_REQ_IND: {
        const struct hogpd_report_req_ind *ind = param;
        if (ind->operation == HOGPD_OP_REPORT_READ)
            answer_report_read(ind);
        return true;
    }
    case HOGPD_REPORT_UPD_RSP:
        sup_hid_tx_done();       // one report left the radio (frees a B5 cap slot)
        return true;
    case HOGPD_NTF_CFG_IND: {
        const struct hogpd_ntf_cfg_ind *ind = param;
        // Slot-0 (keyboard) input-report notification is the readiness proxy
        // (spec B3): bit HOGPD_CFG_REPORT_NTF_EN << report_idx, report_idx 0.
        bool subscribed = (ind->ntf_cfg[0] & HOGPD_CFG_REPORT_NTF_EN) != 0;
        sup_hid_ladder_set(subscribed ? 3 : (s_connected ? s_base : 0));
        return true;
    }
    case HOGPD_PROTO_MODE_REQ_IND: {
        const struct hogpd_proto_mode_req_ind *ind = param;
        struct hogpd_proto_mode_cfm *cfm =
            KE_MSG_ALLOC(HOGPD_PROTO_MODE_CFM, prf_get_task_from_id(TASK_ID_HOGPD),
                         TASK_APP, hogpd_proto_mode_cfm);
        cfm->conidx     = ind->conidx;
        cfm->status     = GAP_ERR_NO_ERROR;
        cfm->hid_idx    = ind->hid_idx;
        cfm->proto_mode = ind->proto_mode;
        KE_MSG_SEND(cfm);
        return true;
    }
    case HOGPD_ENABLE_RSP:
    case HOGPD_CTNL_PT_IND:
        return true;             // enable ok / suspend is a power hint -- ignore
    default:
        return false;
    }
}
