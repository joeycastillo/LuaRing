/* sr16/explorer/explorer_handler.c */
#include "explorer_handler.h"

/* Build the transport envelope [0xAB][0x01][len BE][crc BE][inner] and send it.
 * APP_BLE_NOTIFY rejects any buffer whose first byte is not 0xAB, so every real
 * reply must go through here. `inner` must fit: EXP_FRAME_HDR + inner_len bytes
 * total, within one notify. */
/* Build [0xAB][01][dataLen BE][crc BE][ 05 09 10 | content ] and send it. The
 * 3-byte category prefix is mandatory: the TX router drops unknown (cat,id). */
#define EXP_CAT_HDR 3u
static void emit(const explorer_ctx *ctx, const uint8_t *content, uint32_t content_len)
{
    uint8_t frame[255];
    uint32_t dlen = EXP_CAT_HDR + content_len;              /* DATA = prefix + content */
    if (EXP_FRAME_HDR + dlen > sizeof frame) return;         /* never overflow */
    uint8_t *data = frame + EXP_FRAME_HDR;
    data[0] = EXP_CAT0; data[1] = EXP_CAT1; data[2] = EXP_CAT2;
    for (uint32_t i = 0u; i < content_len; i++) data[EXP_CAT_HDR + i] = content[i];
    uint16_t crc = ctx->crc16(data, dlen);
    frame[0] = EXP_FRAME_MAGIC;
    frame[1] = EXP_FRAME_FLAGS;
    frame[2] = (uint8_t)(dlen >> 8);
    frame[3] = (uint8_t)dlen;
    frame[4] = (uint8_t)(crc >> 8);
    frame[5] = (uint8_t)crc;
    ctx->notify(frame, EXP_FRAME_HDR + dlen);
}

void explorer_handle(const explorer_ctx *ctx, const uint8_t *payload, uint32_t len)
{
    /* 1) reproduce the stock echo unchanged (raw). On the device this is dropped
     *    for non-0xAB inner payloads exactly as stock behaves; it preserves the
     *    TX-state side effects for the stock command paths we sit in front of. */
    ctx->notify(payload, len);

    if (len == 0u) return;

    /* PING: a bare 0x99 (routed single-byte command). Emits our reply next to
     * the stock canned reply — proves the hook landed and the emit path works. */
    if (payload[0] == EXP_PING_CMD && len == 1u) {
        uint8_t r[3];
        r[0] = 'P'; r[1] = 'I'; r[2] = EXPLORER_VERSION;
        emit(ctx, r, 3u);
        return;
    }

    /* PEEK: 0x88 'K' addr(4 LE) rdlen(2 LE) */
    if (payload[0] == EXP_PEEK_CMD && len == 8u && payload[1] == 'K') {
        uint32_t addr  = (uint32_t)payload[2] | ((uint32_t)payload[3] << 8)
                       | ((uint32_t)payload[4] << 16) | ((uint32_t)payload[5] << 24);
        uint32_t rdlen = (uint32_t)payload[6] | ((uint32_t)payload[7] << 8);
        const uint32_t MAX_PEEK = 4096u;
        const uint32_t IHDR = 9u;                       /* inner 'PK' header */
        const uint32_t OVH = EXP_FRAME_HDR + EXP_CAT_HDR + IHDR;  /* frame+cat+PK per notify */
        if (rdlen > MAX_PEEK) rdlen = MAX_PEEK;
        if (addr + rdlen < addr) rdlen = (uint32_t)(0u - addr);   /* no 32-bit wrap */
        if (ctx->max_notify <= OVH) return;
        uint32_t cap = ctx->max_notify - OVH;
        if (cap > 255u - OVH) cap = 255u - OVH;
        uint32_t off = 0u;
        while (off < rdlen) {
            uint32_t n = rdlen - off;
            if (n > cap) n = cap;
            uint8_t inner[255];
            inner[0] = 'P'; inner[1] = 'K';
            inner[2] = (uint8_t)addr;         inner[3] = (uint8_t)(addr >> 8);
            inner[4] = (uint8_t)(addr >> 16); inner[5] = (uint8_t)(addr >> 24);
            inner[6] = (uint8_t)off;          inner[7] = (uint8_t)(off >> 8);
            inner[8] = (uint8_t)n;
            for (uint32_t i = 0u; i < n; i++) inner[IHDR + i] = ctx->read8(addr + off + i);
            emit(ctx, inner, IHDR + n);
            off += n;
        }
        return;
    }
}
