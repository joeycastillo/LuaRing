/* sr16/tests/test_explorer_handler.c */
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include "explorer_handler.h"

/* --- capture harness: record each ctx->send(cmd,keyflag,content,len) --- */
#define MAXF 4096
static uint8_t cap[MAXF][300];
static uint32_t caplen[MAXF];
static uint32_t capcmd[MAXF], capkf[MAXF];
static int ncap;
static uint8_t mem[0x2000];
static uint32_t mem_base;

static uint8_t t_read8(uint32_t a) { return mem[a - mem_base]; }
static void t_send(uint32_t cmd, uint32_t kf, const void *b, uint32_t n) {
    capcmd[ncap] = cmd; capkf[ncap] = kf; memcpy(cap[ncap], b, n); caplen[ncap] = n; ncap++;
}
static void reset(void) { ncap = 0; memset(cap, 0, sizeof cap); }
static explorer_ctx CTX(uint32_t mn) {
    explorer_ctx c;
    c.read8 = t_read8; c.send = t_send; c.max_notify = mn;
    return c;
}
static void fill_mem(uint32_t base) {
    mem_base = base;
    for (int i = 0; i < 0x2000; i++) mem[i] = (uint8_t)(i & 0xFF);
}
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void test_ping(void) {
    reset();
    explorer_ctx c = CTX(20);
    uint8_t p[1] = {EXP_PING_CMD};
    explorer_handle(&c, p, 1);
    assert(ncap == 1);
    assert(capcmd[0] == EXP_CMD16 && capkf[0] == EXP_KEYFLAG);
    assert(caplen[0] == 3 && cap[0][0] == 'P' && cap[0][1] == 'I' && cap[0][2] == 0x01);
    printf("test_ping OK\n");
}

static void test_ignores_non_command(void) {
    reset();
    explorer_ctx c = CTX(20);
    uint8_t p[1] = {0x42};   /* 'B' — not ours; no send */
    explorer_handle(&c, p, 1);
    assert(ncap == 0);
    printf("test_ignores_non_command OK\n");
}

static void test_peek_single_frame(void) {
    reset();
    fill_mem(0x20000000);
    explorer_ctx c = CTX(30); /* cap = 30-9-9 = 12 data bytes/frame */
    uint8_t p[8];
    p[0] = EXP_PEEK_CMD; p[1] = 'K'; put32(p + 2, 0x20000000); p[6] = 8; p[7] = 0;
    explorer_handle(&c, p, 8);
    assert(ncap == 1);
    assert(capcmd[0] == EXP_CMD16 && capkf[0] == EXP_KEYFLAG);
    const uint8_t *in = cap[0];
    assert(caplen[0] == 9 + 8);
    assert(in[0] == 'P' && in[1] == 'K' && in[6] == 0 && in[7] == 0 && in[8] == 8);
    for (int i = 0; i < 8; i++) assert(in[9 + i] == (uint8_t)i);
    printf("test_peek_single_frame OK\n");
}

static void test_peek_chunks_and_reassembles(void) {
    reset();
    fill_mem(0x20000000);
    explorer_ctx c = CTX(23); /* cap = 23-9-9 = 5 data bytes/frame */
    uint8_t p[8];
    p[0] = EXP_PEEK_CMD; p[1] = 'K'; put32(p + 2, 0x20000000); p[6] = 12; p[7] = 0;
    explorer_handle(&c, p, 8);
    assert(ncap == 3);                       /* ceil(12/5)=3 frames */
    uint8_t re[12]; int total = 0;
    for (int f = 0; f < ncap; f++) {
        const uint8_t *in = cap[f];
        uint32_t off = in[6] | (in[7] << 8);
        uint8_t cnt = in[8];
        assert(caplen[f] == 9u + cnt);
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
    for (int f = 0; f < ncap; f++) got += cap[f][8];
    assert(got == 4096); /* MAX_PEEK */
    printf("test_peek_rdlen_clamped OK\n");
}

int main(void) {
    test_ping();
    test_ignores_non_command();
    test_peek_single_frame();
    test_peek_chunks_and_reassembles();
    test_peek_rdlen_clamped();
    printf("ALL OK\n");
    return 0;
}
