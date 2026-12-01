#include "rsx_vp_bulk.h"
#include <assert.h>
#include <stdio.h>

static uint32_t rng = 0x743129e1u;
static uint32_t random_u32(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}
static void scalar_word(uint8_t* dst, const uint8_t* src)
{
    dst[0] = src[3]; dst[1] = src[2]; dst[2] = src[1]; dst[3] = src[0];
}

int main(void)
{
    uint8_t source[32 * 4 + 1], a[8192], b[8192];
    unsigned comparisons = 0;
    for (unsigned step = 0; step < 20000; ++step) {
        const uint32_t words = 1u + random_u32() % 32u;
        for (unsigned i = 0; i < sizeof(source); ++i) source[i] = (uint8_t)random_u32();
        memset(a, 0x5a, sizeof(a)); memcpy(b, a, sizeof(a));
        uint32_t cur = random_u32() % (sizeof(a) + 1u), other = cur;
        if (step % 3u == 0) cur = other = sizeof(a) - random_u32() % 129u;
        uint32_t high = random_u32() % (sizeof(a) + 1u), high2 = high;
        int dirty = step & 1u, dirty2 = dirty;
        for (unsigned repeat = 0; repeat < 2; ++repeat) {
            uint32_t cursor = cur, cursor2 = other;
            for (uint32_t i = 0; i < words; ++i) {
                if (cursor + 4u > sizeof(a)) continue;
                uint8_t data[4]; scalar_word(data, source + 1 + i * 4u);
                if (memcmp(a + cursor, data, 4)) { memcpy(a + cursor, data, 4); dirty = 1; }
                cursor += 4u;
                if (cursor > high) { high = cursor; dirty = 1; }
            }
            assert(rsx_vp_bulk_ucode(b, sizeof(b), &cursor2, &high2, &dirty2, source + 1, words));
            assert(cursor == cursor2 && high == high2 && dirty == dirty2 && !memcmp(a, b, sizeof(a)));
            ++comparisons;
            dirty = dirty2 = 0; /* second identical upload may not set dirty */
        }
        memset(a, 0x71, sizeof(a)); memcpy(b, a, sizeof(a));
        uint32_t reg = random_u32() % 32u;
        uint32_t n = words > 32u - reg ? 32u - reg : words;
        uint32_t load = random_u32() % 520u;
        if (step % 3u == 0) load = 504u + random_u32() % 16u;
        uint32_t lo = random_u32() % 512u, hi = random_u32() % 512u, lo2 = lo, hi2 = hi;
        dirty = dirty2 = step & 1u;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t slot = load + (reg + i) / 4u;
            if (slot >= 512u) continue;
            scalar_word(a + (slot * 4u + ((reg + i) & 3u)) * 4u, source + 1 + i * 4u);
            if (!dirty) { lo = hi = slot; dirty = 1; }
            else { if (slot < lo) lo = slot; if (slot > hi) hi = slot; }
        }
        assert(rsx_vp_bulk_constants(b, 512, load, reg, n, source + 1, &lo2, &hi2, &dirty2));
        assert(lo == lo2 && hi == hi2 && dirty == dirty2 && !memcmp(a, b, sizeof(a)));
        ++comparisons;
    }
    uint32_t lo = 1, hi = 2; int dirty = 0;
    assert(!rsx_vp_bulk_constants(b, 512, UINT32_MAX, 4, 1, source + 1, &lo, &hi, &dirty));
    assert(!rsx_vp_bulk_constants(b, 512, 0, 31, 2, source + 1, &lo, &hi, &dirty));
    assert(lo == 1 && hi == 2 && !dirty);
    printf("VP bulk (SSE2=%d): %u exact state comparisons passed\n", RSX_VP_BULK_SSE2, comparisons);
    return 0;
}
