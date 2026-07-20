/* sr16/explorer/explorer_handler.h */
#ifndef EXPLORER_HANDLER_H
#define EXPLORER_HANDLER_H
#include <stdint.h>

#define EXPLORER_VERSION 0x01u

/* The ASCII channel (FUN_1000D21C) is reached only for a WHITELIST of first
 * bytes, and (bench 2026-07-20) it appears to accept *recognized* commands only
 * — a bare 0x99 reaches us, 0x99+extra does not. So we split:
 *   PING = a bare 0x99 (a proven-routed single-byte command). Diagnostic: if
 *          our reply shows up next to the stock canned reply, hook+emit work.
 *   PEEK = 0x88 + 'K' + addr(4) + rdlen(2). 0x88 is the one whitelisted byte
 *          that is a genuine multi-byte prefix (the category dispatcher), so it
 *          is the most likely to carry our args. */
#define EXP_PING_CMD 0x99u
#define EXP_PEEK_CMD 0x88u

typedef struct {
    uint8_t  (*read8)(uint32_t addr);
    void     (*notify)(const void *buf, uint32_t len);   /* APP_BLE_NOTIFY: needs a framed buf */
    uint16_t (*crc16)(const void *buf, uint32_t len);     /* CRC-16/ARC (FUN_1001484C on target) */
    uint32_t max_notify;
} explorer_ctx;

/* Transport envelope our replies must wear (else APP_BLE_NOTIFY drops them):
 *   [0xAB][0x01][dataLen:u16 BE][crc16:u16 BE][DATA...]
 * AND the DATA must begin with a KNOWN (category,id) 16-bit command — the TX
 * router (FUN_10012528) binary-searches (DATA[0]<<8)|DATA[1] and silently drops
 * unknown commands. 0x0509 (SpO2-history) is known and forwards DATA verbatim,
 * so we ride it: DATA = [0x05,0x09,0x10] + our real payload. The CLI strips the
 * 3-byte prefix. (Bench-confirmed 2026-07-20 — this was why every reply vanished.) */
#define EXP_FRAME_MAGIC 0xABu
#define EXP_FRAME_FLAGS 0x01u
#define EXP_FRAME_HDR   6u
#define EXP_CAT0 0x05u   /* category: SpO2 history (a known, verbatim-forwarding cmd) */
#define EXP_CAT1 0x09u   /* id */
#define EXP_CAT2 0x10u   /* keyFlag */

/* Handle one control-channel payload. Reproduces the stock echo, then
 * dispatches our 'P'-namespaced sub-commands. Total: never writes memory,
 * never branches on read data, never faults on its own logic. */
void explorer_handle(const explorer_ctx *ctx, const uint8_t *payload, uint32_t len);

#endif
