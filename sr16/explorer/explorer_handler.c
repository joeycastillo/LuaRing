/* sr16/explorer/explorer_handler.c */
#include "explorer_handler.h"

/* Send `content` as a notification. FUN_1001FDEA (ctx->send) does all the
 * framing (0xAB, length, CRC), prepends the [cmd,keyflag] header, and forwards
 * `content` verbatim to B003. So we just hand it our raw content. */
static void emit(const explorer_ctx *ctx, const uint8_t *content, uint32_t content_len)
{
    ctx->send(EXP_CMD16, EXP_KEYFLAG, content, content_len);
}

void explorer_handle(const explorer_ctx *ctx, const uint8_t *payload, uint32_t len)
{
    /* our command byte is EXP_PING_CMD (bare 0x99, a routed single byte) or
     * EXP_PEEK_CMD (0x88, the multi-byte prefix). */
    if (len == 0u) return;

    /* PING: bare 0x99 -> reply content {'P','I',version} */
    if (payload[0] == EXP_PING_CMD && len == 1u) {
        uint8_t r[3];
        r[0] = 'P'; r[1] = 'I'; r[2] = EXPLORER_VERSION;
        emit(ctx, r, 3u);
        return;
    }

    /* PEEK: 0x88 'K' addr(4 LE) rdlen(2 LE) -> streamed {'P','K',addr,off,n,data} */
    if (payload[0] == EXP_PEEK_CMD && len == 8u && payload[1] == 'K') {
        uint32_t addr  = (uint32_t)payload[2] | ((uint32_t)payload[3] << 8)
                       | ((uint32_t)payload[4] << 16) | ((uint32_t)payload[5] << 24);
        uint32_t rdlen = (uint32_t)payload[6] | ((uint32_t)payload[7] << 8);
        const uint32_t MAX_PEEK = 4096u;
        const uint32_t IHDR = 9u;                       /* inner 'PK' content header */
        const uint32_t SEND_OVH = 9u;                   /* FUN_1001FDEA hdr: 6 frame + 3 cmd/kf */
        const uint32_t OVH = SEND_OVH + IHDR;           /* per-notify overhead */
        if (rdlen > MAX_PEEK) rdlen = MAX_PEEK;
        if (addr + rdlen < addr) rdlen = (uint32_t)(0u - addr);   /* no 32-bit wrap */
        if (ctx->max_notify <= OVH) return;
        uint32_t cap = ctx->max_notify - OVH;
        if (cap > 255u - OVH) cap = 255u - OVH;
        uint32_t off = 0u;
        while (off < rdlen) {
            uint32_t n = rdlen - off;
            if (n > cap) n = cap;
            uint8_t content[255];
            content[0] = 'P'; content[1] = 'K';
            content[2] = (uint8_t)addr;         content[3] = (uint8_t)(addr >> 8);
            content[4] = (uint8_t)(addr >> 16); content[5] = (uint8_t)(addr >> 24);
            content[6] = (uint8_t)off;          content[7] = (uint8_t)(off >> 8);
            content[8] = (uint8_t)n;
            for (uint32_t i = 0u; i < n; i++) content[IHDR + i] = ctx->read8(addr + off + i);
            emit(ctx, content, IHDR + n);
            off += n;
        }
        return;
    }
}
