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
    /* send(cmd16, keyflag, buf, len): the FORWARDING notify pusher FUN_1001FDEA.
     * It builds [0xAB][type|1][len+3 BE][crc BE][cmd_hi][cmd_lo][keyflag][buf...],
     * memcpying buf VERBATIM, computes the CRC itself, and pushes to B003. This
     * is the notification *push* path — NOT FUN_10013CF8 (the command-responder
     * that rebuilds from device state and discarded our payload). */
    void     (*send)(uint32_t cmd16, uint32_t keyflag, const void *buf, uint32_t len);
    uint32_t max_notify;
} explorer_ctx;

/* Carrier (cmd,keyflag) our replies ride. FUN_1001FDEA forwards regardless of
 * cmd (the send channel doesn't validate it), so any works; 0x0502 (activity)
 * is proven to reach B003. The device prepends [05 02 10] to DATA; CLI strips it. */
#define EXP_CMD16   0x0502u
#define EXP_KEYFLAG 0x10u
#define EXP_CAT0 0x05u
#define EXP_CAT1 0x02u
#define EXP_CAT2 0x10u

/* Handle one control-channel payload. Reproduces the stock echo, then
 * dispatches our 'P'-namespaced sub-commands. Total: never writes memory,
 * never branches on read data, never faults on its own logic. */
void explorer_handle(const explorer_ctx *ctx, const uint8_t *payload, uint32_t len);

#endif
