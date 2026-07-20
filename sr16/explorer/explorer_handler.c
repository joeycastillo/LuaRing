/* sr16/explorer/explorer_handler.c */
#include "explorer_handler.h"

void explorer_handle(const explorer_ctx *ctx, const uint8_t *payload, uint32_t len)
{
    /* 1) reproduce the stock echo for EVERY command (byte-identical to stock) */
    ctx->notify(payload, len);

    /* 2) our namespace is first byte 'P' (0x50), sub-op in payload[1] */
    if (len < 2u || payload[0] != 'P') return;

    if (payload[1] == 'I' && len == 2u) {              /* PING */
        uint8_t r[3];
        r[0] = 'P'; r[1] = 'I'; r[2] = EXPLORER_VERSION;
        ctx->notify(r, 3u);
        return;
    }

    if (payload[1] == 'K' && len == 8u) {              /* PEEK */
        uint32_t addr  = (uint32_t)payload[2] | ((uint32_t)payload[3] << 8)
                       | ((uint32_t)payload[4] << 16) | ((uint32_t)payload[5] << 24);
        uint32_t rdlen = (uint32_t)payload[6] | ((uint32_t)payload[7] << 8);
        const uint32_t MAX_PEEK = 4096u;
        const uint32_t HDR = 9u;
        if (rdlen > MAX_PEEK) rdlen = MAX_PEEK;
        if (addr + rdlen < addr) rdlen = (uint32_t)(0u - addr);   /* no 32-bit wrap */
        if (ctx->max_notify <= HDR) return;
        uint32_t cap = ctx->max_notify - HDR;
        if (cap > 246u) cap = 246u;                                /* keep frame <= 255 */
        uint32_t off = 0u;
        while (off < rdlen) {
            uint32_t n = rdlen - off;
            if (n > cap) n = cap;
            uint8_t frame[255];
            frame[0] = 'P'; frame[1] = 'K';
            frame[2] = (uint8_t)addr;         frame[3] = (uint8_t)(addr >> 8);
            frame[4] = (uint8_t)(addr >> 16); frame[5] = (uint8_t)(addr >> 24);
            frame[6] = (uint8_t)off;          frame[7] = (uint8_t)(off >> 8);
            frame[8] = (uint8_t)n;
            for (uint32_t i = 0u; i < n; i++) frame[HDR + i] = ctx->read8(addr + off + i);
            ctx->notify(frame, HDR + n);
            off += n;
        }
        return;
    }
}
