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
static uint8_t mem[0x1000];
static uint32_t mem_base;

static uint8_t t_read8(uint32_t a) { return mem[a - mem_base]; }
static void t_notify(const void *b, uint32_t n) { memcpy(cap[ncap], b, n); caplen[ncap] = n; ncap++; }
static void reset(void) { ncap = 0; memset(cap, 0, sizeof cap); }

static explorer_ctx CTX(uint32_t mn) {
    explorer_ctx c;
    c.read8 = t_read8;
    c.notify = t_notify;
    c.max_notify = mn;
    return c;
}

static void fill_mem(uint32_t base) {
    mem_base = base;
    for (int i = 0; i < 0x1000; i++) mem[i] = (uint8_t)(i & 0xFF);
}
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void test_ping(void) {
    reset();
    explorer_ctx c = CTX(20);
    uint8_t p[2] = {'P', 'I'};
    explorer_handle(&c, p, 2);
    /* frame 0 = echo of the command, frame 1 = PING reply */
    assert(ncap == 2);
    assert(caplen[0] == 2 && cap[0][0] == 'P' && cap[0][1] == 'I');
    assert(caplen[1] == 3 && cap[1][0] == 'P' && cap[1][1] == 'I' && cap[1][2] == 0x01);
    printf("test_ping OK\n");
}

static void test_echo_only_for_non_P(void) {
    reset();
    explorer_ctx c = CTX(20);
    uint8_t p[1] = {0x42}; /* 'B' — not ours; must echo and do nothing else */
    explorer_handle(&c, p, 1);
    assert(ncap == 1 && caplen[0] == 1 && cap[0][0] == 0x42);
    printf("test_echo_only_for_non_P OK\n");
}

static void test_peek_single_frame(void) {
    reset();
    fill_mem(0x20000000);
    explorer_ctx c = CTX(20); /* cap = 20-9 = 11 data bytes/frame */
    uint8_t p[8];
    p[0] = 'P'; p[1] = 'K';
    put32(p + 2, 0x20000000);
    p[6] = 8; p[7] = 0; /* rdlen=8 */
    explorer_handle(&c, p, 8);
    /* frame 0 = echo (8 bytes); frame 1 = data */
    assert(ncap == 2);
    assert(cap[1][0] == 'P' && cap[1][1] == 'K');
    assert(cap[1][6] == 0 && cap[1][7] == 0); /* off=0 */
    assert(cap[1][8] == 8);                   /* n=8 */
    for (int i = 0; i < 8; i++) assert(cap[1][9 + i] == (uint8_t)i);
    printf("test_peek_single_frame OK\n");
}

static void test_peek_chunks_and_reassembles(void) {
    reset();
    fill_mem(0x20000000);
    explorer_ctx c = CTX(20); /* 11 data bytes/frame */
    uint8_t p[8];
    p[0] = 'P'; p[1] = 'K';
    put32(p + 2, 0x20000000);
    p[6] = 25; p[7] = 0; /* rdlen=25 */
    explorer_handle(&c, p, 8);
    /* echo + ceil(25/11)=3 data frames */
    assert(ncap == 1 + 3);
    uint8_t re[25];
    int total = 0;
    for (int f = 1; f < ncap; f++) {
        uint32_t off = cap[f][6] | (cap[f][7] << 8);
        uint8_t n = cap[f][8];
        for (int i = 0; i < n; i++) re[off + i] = cap[f][9 + i];
        total += n;
    }
    assert(total == 25);
    for (int i = 0; i < 25; i++) assert(re[i] == (uint8_t)i);
    printf("test_peek_chunks_and_reassembles OK\n");
}

static void test_peek_rdlen_clamped(void) {
    reset();
    fill_mem(0x20000000);
    explorer_ctx c = CTX(255);
    uint8_t p[8];
    p[0] = 'P'; p[1] = 'K';
    put32(p + 2, 0x20000000);
    p[6] = 0x00; p[7] = 0x40; /* rdlen=0x4000=16384 */
    explorer_handle(&c, p, 8);
    uint32_t got = 0;
    for (int f = 1; f < ncap; f++) got += cap[f][8];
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
