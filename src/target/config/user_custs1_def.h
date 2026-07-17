// user_custs1_def.h -- the SR08 console service, attribute indices.
// UUIDs are pinned in the 3b spec section 5; the table lives in the .c.
// custs1 speaks TABLE INDICES to the app: CUSTS1_VAL_WRITE_IND.handle and
// CUSTS1_VAL_NTF_REQ.handle are indices into custs1_att_db, not ATT handles
// (custs1_task.c gattc_write_req_ind_handler / custs1_val_ntf_req_handler).
#ifndef _USER_CUSTS1_DEF_H_
#define _USER_CUSTS1_DEF_H_

// 56a22a82-a48c-438f-8f96-b69a6ce14bf2  service
// a2fa06ee-96ce-492d-af74-4537467d0d28  CONSOLE_RX   (verb in: write / write-no-rsp)
// 15bb0214-bc15-48d4-b10c-29d719ae449e  CONSOLE_TX   (reply out: notify)
// 9072e8fd-2c2c-4da9-a6e6-ec3192afe3e2  BYTECODE_RX  (bytecode in: binary stream,
//                                       Phase 5; pinned in the Phase-5 spec 5)

#define SR08_CONSOLE_RX_MAX    120  // one verb line, NUL-terminated app-side
#define SR08_CONSOLE_TX_MAX     20  // reply chunk size (fits the default MTU)
#define SR08_BYTECODE_RX_MAX   244  // one stream write (covers MTU 247's 244)

enum
{
    SR08_CONSOLE_IDX_SVC = 0,

    SR08_CONSOLE_IDX_RX_CHAR,
    SR08_CONSOLE_IDX_RX_VAL,

    SR08_CONSOLE_IDX_TX_CHAR,
    SR08_CONSOLE_IDX_TX_VAL,
    SR08_CONSOLE_IDX_TX_CCC,   // mandatory: custs1's NTF path asserts on it
                               // (custs1_task.c: get_cfg_handle -> ASSERT_ERROR)

    SR08_CONSOLE_IDX_BC_CHAR,  // BYTECODE_RX (Phase 5): raw .rbc, no framing
    SR08_CONSOLE_IDX_BC_VAL,   // beyond the 12-byte RBCP prologue

    SR08_CONSOLE_IDX_NB,
};

// The breaker-gated profile add (defined in user_proxr.c, wired into
// cust_prf_funcs[] as db_create_func). Tripped breaker -> the console is
// not added and boot continues straight to advertising.
void sr08_console_create_db(void);

#endif
