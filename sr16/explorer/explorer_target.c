/* sr16/explorer/explorer_target.c
 * Runtime seam for the appended blob. our_handler is entered from the
 * retargeted bl at 0x1000D238 with r0=payload, r1=len (AAPCS). It reproduces
 * the stock echo and dispatches PING/PEEK via the portable handler.
 * The blob is linked to load at 0x1002D7F0 and calls stock APP_BLE_NOTIFY
 * by absolute address. */
#include <stdint.h>
#include "explorer_handler.h"

#define APP_SEND_ADDR       0x1001FDEAu   /* FUN_1001FDEA(cmd16,keyflag,buf,len): forwarding push */
#define APP_MTU_ADDR        0x1001DA8Eu   /* FUN_1001DA8E(): negotiated ATT_MTU     */
#define MAX_NOTIFY_DEFAULT  20u           /* safe BLE floor if MTU can't be read    */

static void tgt_send(uint32_t cmd16, uint32_t keyflag, const void *buf, uint32_t len) {
    ((void (*)(uint32_t, uint32_t, const void *, uint32_t))(APP_SEND_ADDR | 1u))(cmd16, keyflag, buf, len);
}
static uint8_t tgt_read8(uint32_t addr) {
    return *(volatile uint8_t *)(uintptr_t)addr;
}
static uint32_t tgt_mtu(void) {
    return ((uint32_t (*)(void))(APP_MTU_ADDR | 1u))();
}

/* Entry from the retargeted bl. Keep the name stable: the linker places it
 * first (see par2860.ld ENTRY + KEEP). */
void our_handler(uint8_t *payload, uint32_t len) {
    explorer_ctx ctx;
    uint32_t mtu = tgt_mtu();
    ctx.read8 = tgt_read8;
    ctx.send = tgt_send;
    /* One notify per frame: budget = MTU - 4 (keeps FUN_1001FDEA single-packet,
     * so we never trip its own multi-packet chunking). Floor if MTU looks bogus. */
    ctx.max_notify = (mtu > 24u && mtu < 600u) ? (mtu - 4u) : MAX_NOTIFY_DEFAULT;
    explorer_handle(&ctx, payload, len);
}
