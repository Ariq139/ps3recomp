#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../libs/video/gcm_fifo_packet_map.h"

static uint16_t pages[4096];
static unsigned lookups;
static uint32_t translate(uint32_t io)
{
    ++lookups;
    const uint16_t ea = pages[io >> 20];
    return ea == 0xFFFFu ? 0 : ((uint32_t)ea << 20) | (io & 0xFFFFFu);
}

static int oracle(uint32_t get, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!translate(get + 4u + i * 4u)) return 0;
    return 1;
}

static void check(uint32_t get, uint32_t count)
{
    lookups = 0;
    const int expected = oracle(get, count);
    lookups = 0;
    assert(gcm_fifo_arguments_mapped(get, count, translate) == expected);
    assert(lookups <= (count ? 2u : 0u)); /* max packet = 2047 words */
}

static uint32_t rng = 0x4582ab91u;
static uint32_t next(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}

int main(void)
{
    memset(pages, 0xFF, sizeof(pages));
    pages[0] = 1; pages[1] = 2; pages[4095] = 3;
    check(0, 0);
    check(0, 2047);
    assert(lookups == 1);
    check(0xFFFF8u, 3);
    assert(lookups == 2);
    pages[1] = 0xFFFFu; check(0xFFFF8u, 3);
    pages[1] = 0; check(0xFFFF8u, 3); /* EA zero is the sentinel */
    pages[1] = 0x1000; check(0xFFFF8u, 3); /* same truncated EA */
    check(0xFFFF9u, 3); /* nonzero low bits after crossing */
    check(0xFFFFFFF8u, 3); /* modulo-32-bit IO offset */
    pages[0] = 0; check(0xFFFFFFF8u, 3);
    for (unsigned i = 0; i < 200000; ++i) {
        const uint32_t page = next() & 4095u;
        const uint32_t count = next() & 2047u;
        const uint32_t offset = i & 1 ? next() & 0xFFFFFu : 0xFFFFFu - (next() & 8191u);
        const uint32_t get = (page << 20) | offset;
        pages[page] = (uint16_t)next();
        pages[(page + 1) & 4095u] = i % 5 == 0 ? 0xFFFFu : i % 5 == 1 ? 0u : (uint16_t)next();
        check(get, count);
    }
    puts("GCM packet map: 200000 randomized comparisons plus boundary cases passed");
    return 0;
}
