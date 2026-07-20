/* sr16/tests/test_explorer_handler.c */
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include "explorer_handler.h"

/* --- capture harness --- */
#define MAXF 64
static uint8_t cap[MAXF][300];
static uint32_t caplen[MAXF];
static int ncap;
static uint8_t mem[0x2000];
static uint32_t mem_base;

static uint8_t t_read8(uint32_t a) { return mem[a - mem_base]; }
static void t_notify(const void *b, uint32_t n) { memcpy(cap[ncap], b, n); caplen[ncap] = n; ncap++; }

/* CRC-16/ARC, same as the firmware's FUN_1001484C (verified in test_par2860_frame.py) */
static uint16_t t_crc16(const void *buf, uint32_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    uint16_t crc = 0;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) crc = (crc & 1) ? ((crc >> 1) ^ 0xA001) : (crc >> 1);
    }
    return crc;
}

static void reset(void) { ncap = 0; memset(cap, 0, sizeof cap); }
static explorer_ctx CTX(uint32_t mn) {
    explorer_ctx c;
    c.read8 = t_read8; c.notify = t_notify; c.crc16 = t_crc16; c.max_notify = mn;
    return c;
}
static void fill_mem(uint32_t base) {
    mem_base = base;
    for (int i = 0; i < 0x2000; i++) mem[i] = (uint8_t)(i & 0xFF);
}
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

/* validate a captured transport frame, verify the mandatory 05 09 10 category
 * prefix, and return our CONTENT (past the prefix) length; *inner -> content. */
static uint32_t unframe(int f, const uint8_t **inner) {
    assert(caplen[f] >= EXP_FRAME_HDR);
    assert(cap[f][0] == EXP_FRAME_MAGIC && cap[f][1] == EXP_FRAME_FLAGS);
    uint32_t n = (cap[f][2] << 8) | cap[f][3];              /* DATA length */
    assert(caplen[f] == EXP_FRAME_HDR + n);
    uint16_t want = (cap[f][4] << 8) | cap[f][5];
    assert(t_crc16(cap[f] + EXP_FRAME_HDR, n) == want);     /* crc over DATA */
    const uint8_t *data = cap[f] + EXP_FRAME_HDR;
    assert(n >= 3 && data[0] == EXP_CAT0 && data[1] == EXP_CAT1 && data[2] == EXP_CAT2);
    *inner = data + 3;                                       /* skip category prefix */
    return n - 3;                                            /* content length */
}

static void test_ping(void) {
    reset();
    explorer_ctx c = CTX(20);
    uint8_t p[1] = {EXP_PING_CMD};      /* bare 0x99 */
    explorer_handle(&c, p, 1);
    assert(ncap == 2);
    /* frame 0 = raw echo of the command (dropped on-device, kept for stock parity) */
    assert(caplen[0] == 1 && cap[0][0] == EXP_PING_CMD);
    /* frame 1 = framed PING reply */
    const uint8_t *in; uint32_t n = unframe(1, &in);
    assert(n == 3 && in[0] == 'P' && in[1] == 'I' && in[2] == 0x01);
    printf("test_ping OK\n");
}

static void test_echo_only_for_non_P(void) {
    reset();
    explorer_ctx c = CTX(20);
    uint8_t p[1] = {0x42}; /* 'B' — not ours; raw echo only, no framed reply */
    explorer_handle(&c, p, 1);
    assert(ncap == 1 && caplen[0] == 1 && cap[0][0] == 0x42);
    printf("test_echo_only_for_non_P OK\n");
}

static void test_peek_single_frame(void) {
    reset();
    fill_mem(0x20000000);
    explorer_ctx c = CTX(30); /* cap = 30-6-9 = 15 data bytes/frame */
    uint8_t p[8];
    p[0] = EXP_PEEK_CMD; p[1] = 'K'; put32(p + 2, 0x20000000); p[6] = 8; p[7] = 0;
    explorer_handle(&c, p, 8);
    assert(ncap == 2);                       /* echo + 1 data frame */
    const uint8_t *in; uint32_t n = unframe(1, &in);
    assert(n == 9 + 8);
    assert(in[0] == 'P' && in[1] == 'K');
    assert(in[6] == 0 && in[7] == 0 && in[8] == 8);   /* off=0, n=8 */
    for (int i = 0; i < 8; i++) assert(in[9 + i] == (uint8_t)i);
    printf("test_peek_single_frame OK\n");
}

static void test_peek_chunks_and_reassembles(void) {
    reset();
    fill_mem(0x20000000);
    explorer_ctx c = CTX(23); /* cap = 23-6-3-9 = 5 data bytes/frame */
    uint8_t p[8];
    p[0] = EXP_PEEK_CMD; p[1] = 'K'; put32(p + 2, 0x20000000); p[6] = 12; p[7] = 0;
    explorer_handle(&c, p, 8);
    assert(ncap == 1 + 3);                   /* echo + ceil(12/5)=3 data frames */
    uint8_t re[12]; int total = 0;
    for (int f = 1; f < ncap; f++) {
        const uint8_t *in; uint32_t n = unframe(f, &in);
        uint32_t off = in[6] | (in[7] << 8);
        uint8_t cnt = in[8];
        assert(n == 9 + cnt);
        for (uint32_t i = 0; i < cnt; i++) re[off + i] = in[9 + i];
        total += cnt;
    }
    assert(total == 12);
    for (int i = 0; i < 12; i++) assert(re[i] == (uint8_t)i);
    printf("test_peek_chunks_and_reassembles OK\n");
}

static void test_peek_rdlen_clamped(void) {
    reset();
    fill_mem(0x20000000);
    explorer_ctx c = CTX(255);
    uint8_t p[8];
    p[0] = EXP_PEEK_CMD; p[1] = 'K'; put32(p + 2, 0x20000000); p[6] = 0x00; p[7] = 0x40; /* rdlen=0x4000 */
    explorer_handle(&c, p, 8);
    uint32_t got = 0;
    for (int f = 1; f < ncap; f++) {
        const uint8_t *in; unframe(f, &in);
        got += in[8];
    }
    assert(got == 4096); /* MAX_PEEK */
    printf("test_peek_rdlen_clamped OK\n");
}

int main(void) {
    test_ping();
    test_echo_only_for_non_P();
    test_peek_single_frame();
    test_peek_chunks_and_reassembles();
    test_peek_rdlen_clamped();
    printf("ALL OK\n");
    return 0;
}
