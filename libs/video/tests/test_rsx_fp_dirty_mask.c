#include "rsx_fp_dirty_mask.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t rng = 0x3d491dabu;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

/* The old dirty-byte bank is the oracle. Compare the exact visitation order
 * for repeated partial refreshes, full invalidation, and deferred decode. */
static unsigned compare_and_drain(rsx_fp_dirty_mask* mask, uint8_t* dirty, unsigned count)
{
    unsigned cursor = 0, checked = 0;
    for (unsigned w = 0; w < RSX_FP_DIRTY_MASK_WORDS; ++w) {
        uint32_t bits = mask->words[w];
        while (bits) {
            const unsigned index = w * 32u + rsx_fp_dirty_mask_first(bits);
            while (cursor < count && !dirty[cursor]) ++cursor;
            assert(index == cursor && index < count);
            dirty[cursor++] = 0;
            ++checked;
            bits &= bits - 1u;
        }
        mask->words[w] = 0;
    }
    while (cursor < count) assert(!dirty[cursor++]);
    return checked;
}

int main(void)
{
    rsx_fp_dirty_mask mask = {0};
    uint8_t dirty[RSX_FP_DIRTY_MASK_CAPACITY] = {0};
    unsigned decoded = 0;
    for (unsigned n = 0; n <= RSX_FP_DIRTY_MASK_CAPACITY; ++n) {
        rsx_fp_dirty_mask_mark_all(&mask, n);
        memset(dirty, 1, n);
        assert(compare_and_drain(&mask, dirty, n) == n);
    }
    unsigned count = 128, expected = 0, comparisons = 0;
    for (unsigned n = 0; n < 200000; ++n) {
        if (!(n % 101u)) {
            /* Simulate eviction/rebuild while deferred constants exist. */
            count = rnd() % (RSX_FP_DIRTY_MASK_CAPACITY + 1u);
            memset(dirty, 0, sizeof(dirty));
            memset(dirty, 1, count);
            rsx_fp_dirty_mask_mark_all(&mask, count);
            expected = count;
        } else if (count) {
            const unsigned i = rnd() % count;
            if (!dirty[i]) { dirty[i] = 1; ++expected; }
            rsx_fp_dirty_mask_mark(&mask, i); /* repeated mark is idempotent */
        }
        if (!(n % 7u)) {
            const unsigned actual = compare_and_drain(&mask, dirty, count);
            assert(actual == expected);
            decoded += actual;
            expected = 0;
            ++comparisons;
        }
    }
    assert(compare_and_drain(&mask, dirty, count) == expected);
    printf("FP dirty mask: %u deferred-decode comparisons, %u ordered vectors\n", comparisons, decoded);
    return 0;
}
