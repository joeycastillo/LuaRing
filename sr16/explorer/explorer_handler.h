/* sr16/explorer/explorer_handler.h */
#ifndef EXPLORER_HANDLER_H
#define EXPLORER_HANDLER_H
#include <stdint.h>

#define EXPLORER_VERSION 0x01u

/* Our command prefix. The ring's ASCII channel (FUN_1000D21C) only routes a
 * WHITELIST of first bytes to the handler; 'P' is not on it, but 0x99 is (a
 * stock canned-read). We ride 0x99: the stock branch bails on len!=1, so any
 * 0x99+subop (len>=2) suppresses the canned reply and leaves us the field.
 * Sub-op in payload[1]: 'I' ping, 'K' peek. (Bench-confirmed 2026-07-20.) */
#define EXP_CMD 0x99u

typedef struct {
    uint8_t  (*read8)(uint32_t addr);
    void     (*notify)(const void *buf, uint32_t len);   /* APP_BLE_NOTIFY: needs a framed buf */
    uint16_t (*crc16)(const void *buf, uint32_t len);     /* CRC-16/ARC (FUN_1001484C on target) */
    uint32_t max_notify;
} explorer_ctx;

/* Transport envelope our replies must wear (else APP_BLE_NOTIFY drops them):
 *   [0xAB][0x01][payloadLen:u16 BE][crc16:u16 BE][payload...]
 * See par2860_frame.py / GHIDRA_NOTES for the derivation. */
#define EXP_FRAME_MAGIC 0xABu
#define EXP_FRAME_FLAGS 0x01u
#define EXP_FRAME_HDR   6u

/* Handle one control-channel payload. Reproduces the stock echo, then
 * dispatches our 'P'-namespaced sub-commands. Total: never writes memory,
 * never branches on read data, never faults on its own logic. */
void explorer_handle(const explorer_ctx *ctx, const uint8_t *payload, uint32_t len);

#endif
