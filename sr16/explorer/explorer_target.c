/* sr16/explorer/explorer_target.c
 * Runtime seam for the appended blob. our_handler is entered from the
 * retargeted bl at 0x1000D238 with r0=payload, r1=len (AAPCS). It reproduces
 * the stock echo and dispatches PING/PEEK via the portable handler.
 * The blob is linked to load at 0x1002D7F0 and calls stock APP_BLE_NOTIFY
 * by absolute address. */
#include <stdint.h>
#include "explorer_handler.h"

#define APP_BLE_NOTIFY_ADDR 0x10013CF8u
#define MAX_NOTIFY_DEFAULT  20u    /* provisional MTU; confirm on bench (Bench §MTU) */

static void tgt_notify(const void *buf, uint32_t len) {
    ((void (*)(const void *, uint32_t))(APP_BLE_NOTIFY_ADDR | 1u))(buf, len);
}
static uint8_t tgt_read8(uint32_t addr) {
    return *(volatile uint8_t *)(uintptr_t)addr;
}

/* Entry from the retargeted bl. Keep the name stable: the linker places it
 * first (see par2860.ld ENTRY + KEEP). */
void our_handler(uint8_t *payload, uint32_t len) {
    explorer_ctx ctx;
    ctx.read8 = tgt_read8;
    ctx.notify = tgt_notify;
    ctx.max_notify = MAX_NOTIFY_DEFAULT;
    explorer_handle(&ctx, payload, len);
}
