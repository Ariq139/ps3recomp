#include "rsx_draw_run_extended.h"
#include <assert.h>
#include <stdio.h>

#define METHOD 0x1824u
#define HDR(n) (0x40000000u | ((n) << 18) | METHOD)
static uint32_t rng = 0x453d9f27u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static void put32(uint8_t* p, uint32_t v)
{ p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void word(uint8_t* p, uint32_t at, uint32_t count)
{ put32(p, ((count - 1u) << 24) | at); }

/* Independent oracle over the complete two-packet sequence. */
static int oracle(const uint8_t* src, size_t available, uint32_t a, uint32_t b,
    uint32_t h1, uint32_t h2)
{
    if (!a || !b || a+b > RSX_DRAW_PAIR_MAX_WORDS ||
        available < (a+b+1u)*4u || h1 != HDR(a) || h2 != HDR(b)) return 0;
    uint64_t expected = 0, total = 0;
    for (uint32_t i = 0; i < a+b; ++i) {
        const uint8_t* p = src + (i + (i >= a))*4u;
        const uint64_t start = (uint32_t)p[1]*65536u + (uint32_t)p[2]*256u + p[3];
        const uint64_t n = (uint32_t)p[0]+1u;
        if (i && start != expected) return 0;
        expected = start + n; total += n;
        if (expected > 0x1000000u || total > 12288u) return 0;
        if ((i+1u == a || i+1u == a+b) && total%3u) return 0;
    }
    return 1;
}
int main(void)
{
    uint8_t src[(RSX_DRAW_PAIR_MAX_WORDS + 3u)*4u], combined[RSX_DRAW_PAIR_MAX_WORDS*4u];
    unsigned accepted = 0;
    for (unsigned n = 0; n < 200000; ++n) {
        uint32_t a = 1u + rnd()%24u, b = 1u + rnd()%24u;
        uint32_t h1 = HDR(a), h2 = HDR(b);
        uint32_t at = n%17u ? rnd()%0xff0000u : 0xfffff0u;
        for (uint32_t i = 0; i < a+b; ++i) {
            uint32_t count = 3u * (1u+rnd()%85u);
            if (n%7u == 0 && i == a-1u) --count;
            if (n%11u == 0 && i == a) at += 1u;
            word(src+(i+(i>=a))*4u, at & 0xffffffu, count); at += count;
        }
        if (n%13u == 0) h2 ^= 0x2000u; /* different subchannel */
        if (n%19u == 0) h2 ^= 0x40000000u; /* incrementing */
        if (n%23u == 0) h2 ^= 1u; /* malformed */
        put32(src + a*4u, h2);
        size_t len = (a+b+1u)*4u;
        if (n%5u == 0) len = rnd()%len; /* unpublished suffix */
        uint32_t second = 0xdeadbeefu;
        const uint32_t got = rsx_indexed_packet_pair(src, len, h1, a, combined, &second);
        const int want = oracle(src, len, a, b, h1, h2);
        assert((got != 0) == want);
        if (got) {
            ++accepted; assert(got == a+b && second == b);
            assert(!memcmp(combined, src, a*4u));
            assert(!memcmp(combined+a*4u, src+(a+1u)*4u, b*4u));
        } else assert(second == 0xdeadbeefu);
        const uint32_t used = rnd()%1001u, count = rnd()%1001u;
        const int ready = (int)(rnd()&1u), shader = (int)(rnd()&1u), raw = (int)(rnd()&1u);
        assert(rsx_raw_run_preflight(ready, shader, raw, count, used, 1000u) ==
               (ready && shader && raw && count && (uint64_t)used+count <= 1000u));
    }
    /* Two one-word packets are allowed; missing header or argument is not. */
    word(src, 0, 3); put32(src+4, HDR(1)); word(src+8, 3, 3);
    uint32_t second;
    assert(rsx_indexed_packet_pair(src, 12, HDR(1), 1, combined, &second) == 2 && second == 1);
    assert(!rsx_indexed_packet_pair(src, 11, HDR(1), 1, combined, &second));
    assert(!rsx_indexed_packet_pair(src, 7, HDR(1), 1, combined, &second));
    assert(!rsx_indexed_packet_pair(src, 3, HDR(1), 1, combined, &second));
    assert(!rsx_indexed_packet_pair(src, 12, HDR(1), 0, combined, &second));
    assert(!rsx_indexed_packet_pair(src, 12, HDR(1), 48, combined, &second));
    printf("extended draw runs: 200000 packet/preflight comparisons, %u accepted complete pairs\n", accepted);
    return 0;
}
