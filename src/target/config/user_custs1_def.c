// user_custs1_def.c -- the SR08 console service attribute table.
//
// Every layout fact here was pinned by reading the vendored SDK (2026-07-17):
//   struct attm_desc_128       attm_db_128.h:52  {uuid, uuid_size, perm,
//                              max_length, length, value} -- max_length is the
//                              handle OFFSET on characteristic-declaration rows
//                              (unused here: db_cfg->att_tbl is NULL)
//   service row semantics      attm_db_128.c attm_svc_create_db_128: reads ONLY
//                              .uuid_size (selects PERM_UUID_128) and .value
//                              (copied as the 16-byte service UUID); .perm and
//                              .max_length are never read on that row
//   char-decl rows             skipped by the value-init loop (memcmp against
//                              ATT_DECL_CHARACTERISTIC), value auto-generated
//   CCC row                    detected by 16-bit uuid == ATT_DESC_CLIENT_CHAR_CFG
//                              (custs1_task.c write handler dereferences .uuid,
//                              so it must point at a real uint16 constant);
//                              per-connection value managed by custs1 itself
//   custs1_services[]          index boundaries {first, one-past-last} consumed
//                              pairwise by custs1_init (custs1.c create loop)
//   cust_prf_func_callbacks    app_prf_types.h:71 {task_id, att_db, max_nb_att,
//                              db_create_func, enable_func, init_func,
//                              value_wr_validation_func}
//   PERM(access, right)        attm.h:58; access-level bits (RD/WR/NTF) plus
//                              accepted-operation flags (WRITE_REQ/WRITE_COMMAND)
#include "user_custs1_def.h"

#include <stdint.h>

#include "att.h"
#include "attm_db_128.h"
#include "app_prf_types.h"
#include "app_customs.h"
#include "rwip_config.h"

// UUIDs, stored LSB-first (attm convention: 16-byte arrays, reversed from
// the canonical string form).
static const uint8_t console_svc_uuid[ATT_UUID_128_LEN] = {
    0xf2, 0x4b, 0xe1, 0x6c, 0x9a, 0xb6, 0x96, 0x8f,
    0x8f, 0x43, 0x8c, 0xa4, 0x82, 0x2a, 0xa2, 0x56};   // 56a22a82-...-6ce14bf2

static const uint8_t console_rx_uuid[ATT_UUID_128_LEN] = {
    0x28, 0x0d, 0x7d, 0x46, 0x37, 0x45, 0x74, 0xaf,
    0x2d, 0x49, 0xce, 0x96, 0xee, 0x06, 0xfa, 0xa2};   // a2fa06ee-...-467d0d28

static const uint8_t console_tx_uuid[ATT_UUID_128_LEN] = {
    0x9e, 0x44, 0xae, 0x19, 0xd7, 0x29, 0x0c, 0xb1,
    0xd4, 0x48, 0x15, 0xbc, 0x14, 0x02, 0xbb, 0x15};   // 15bb0214-...-19ae449e

static const uint8_t bytecode_rx_uuid[ATT_UUID_128_LEN] = {
    0xe2, 0xe3, 0xaf, 0x92, 0x31, 0xec, 0xe6, 0xa6,
    0xa9, 0x4d, 0x2c, 0x2c, 0xfd, 0xe8, 0x72, 0x90};   // 9072e8fd-...-92afe3e2

// (No 0x2800 constant: attm_svc_create_db_128 never reads the service row's
// .uuid -- only .uuid_size and .value.)
static const uint16_t att_decl_char = ATT_DECL_CHARACTERISTIC;     // 0x2803
static const uint16_t att_desc_ccc  = ATT_DESC_CLIENT_CHAR_CFG;    // 0x2902

const struct attm_desc_128 custs1_att_db[SR08_CONSOLE_IDX_NB] =
{
    // [0] service declaration: uuid_size selects the 128-bit service UUID
    // length; value IS the service UUID. perm/max_length unread on this row.
    [SR08_CONSOLE_IDX_SVC] = {
        .uuid       = console_svc_uuid,
        .uuid_size  = ATT_UUID_128_LEN,
        .perm       = 0,
        .max_length = 0,
        .length     = ATT_UUID_128_LEN,
        .value      = (uint8_t *)console_svc_uuid,
    },

    // CONSOLE_RX: verbs in. Write-with-response and write-without-response.
    [SR08_CONSOLE_IDX_RX_CHAR] = {
        .uuid       = (const uint8_t *)&att_decl_char,
        .uuid_size  = ATT_UUID_16_LEN,
        .perm       = PERM(RD, ENABLE),
        .max_length = 0,
        .length     = 0,
        .value      = NULL,
    },
    [SR08_CONSOLE_IDX_RX_VAL] = {
        .uuid       = console_rx_uuid,
        .uuid_size  = ATT_UUID_128_LEN,
        .perm       = PERM(WR, ENABLE) | PERM(WRITE_REQ, ENABLE)
                    | PERM(WRITE_COMMAND, ENABLE),
        // RI: app-served, never stored -- writes still raise WRITE_IND but
        // skip attmdb_att_set_value (custs1_task.c), saving 120 B of the
        // fixed 3072 B DB heap (rwble_hl_config.h:157). RI lives in
        // max_length's bit space (attm.h:224, attm_value_perm_mask).
        .max_length = PERM(RI, ENABLE) | SR08_CONSOLE_RX_MAX,
        .length     = 0,
        .value      = NULL,
    },

    // CONSOLE_TX: replies out, as notifications, <=20-byte chunks.
    [SR08_CONSOLE_IDX_TX_CHAR] = {
        .uuid       = (const uint8_t *)&att_decl_char,
        .uuid_size  = ATT_UUID_16_LEN,
        .perm       = PERM(RD, ENABLE),
        .max_length = 0,
        .length     = 0,
        .value      = NULL,
    },
    [SR08_CONSOLE_IDX_TX_VAL] = {
        .uuid       = console_tx_uuid,
        .uuid_size  = ATT_UUID_128_LEN,
        .perm       = PERM(NTF, ENABLE),
        // RI: notify payloads ride the NTF_REQ message, never the database.
        .max_length = PERM(RI, ENABLE) | SR08_CONSOLE_TX_MAX,
        .length     = 0,
        .value      = NULL,
    },
    [SR08_CONSOLE_IDX_TX_CCC] = {
        .uuid       = (const uint8_t *)&att_desc_ccc,
        .uuid_size  = ATT_UUID_16_LEN,
        .perm       = PERM(RD, ENABLE) | PERM(WR, ENABLE)
                    | PERM(WRITE_REQ, ENABLE),
        .max_length = sizeof(uint16_t),
        .length     = 0,
        .value      = NULL,
    },

    // BYTECODE_RX (Phase 5): compiled .rbc streams in, RBCP prologue then
    // raw chunks; verdict notifies back on CONSOLE_TX. Same write shape
    // as CONSOLE_RX (with/without response), RI so the DB stores nothing.
    [SR08_CONSOLE_IDX_BC_CHAR] = {
        .uuid       = (const uint8_t *)&att_decl_char,
        .uuid_size  = ATT_UUID_16_LEN,
        .perm       = PERM(RD, ENABLE),
        .max_length = 0,
        .length     = 0,
        .value      = NULL,
    },
    [SR08_CONSOLE_IDX_BC_VAL] = {
        .uuid       = bytecode_rx_uuid,
        .uuid_size  = ATT_UUID_128_LEN,
        .perm       = PERM(WR, ENABLE) | PERM(WRITE_REQ, ENABLE)
                    | PERM(WRITE_COMMAND, ENABLE),
        .max_length = PERM(RI, ENABLE) | SR08_BYTECODE_RX_MAX,
        .length     = 0,
        .value      = NULL,
    },
};

// One service: attribute-index boundaries consumed pairwise by custs1_init.
const uint8_t  custs1_services[]    = {SR08_CONSOLE_IDX_SVC, SR08_CONSOLE_IDX_NB};
const uint8_t  custs1_services_size = 1;
const uint16_t custs1_att_max_nb    = SR08_CONSOLE_IDX_NB;

// The custom-profile table (declared in user_custs_config.h; consumed by
// app.c's db-create walk and app_customs.c's callback lookup). db_create_func
// is the breaker-gated wrapper in user_proxr.c, not app_custs1_create_db
// directly -- a tripped breaker skips the console and boots to advertising.
const struct cust_prf_func_callbacks cust_prf_funcs[] =
{
    {TASK_ID_CUSTS1, custs1_att_db, SR08_CONSOLE_IDX_NB,
     sr08_console_create_db, NULL, NULL, NULL},
    {TASK_ID_INVALID, NULL, 0, NULL, NULL, NULL, NULL},
};
