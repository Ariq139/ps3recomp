#include "../rsx_fp_snapshot_cache.h"
#include <assert.h>
#include <stdio.h>

#define DRAWS 64u
static unsigned char upload[DRAWS * RSX_FP_SNAPSHOT_STRIDE];
static unsigned char expected[DRAWS * RSX_FP_SNAPSHOT_STRIDE];

int main(void)
{
    rsx_fp_snapshot_cache cache = {0};
    uint32_t constants[RSX_FP_SNAPSHOT_MAX_CONSTANTS * 4u] = {0};
    uint32_t alpha[3] = {0x80000000u, 0x3f800000u, 0x40e00000u};
    unsigned hits = 0, checks = 0;
    uint32_t previous_program = 0, previous_hash = 0, previous_count = 0, owner = 0;
    uint32_t previous_constants[RSX_FP_SNAPSHOT_MAX_CONSTANTS * 4u] = {0};
    uint32_t previous_alpha[3] = {0};
    for (unsigned batch = 0; batch < 64; ++batch) {
        cache.valid = 0;
        memset(upload, 0xa5, sizeof(upload));
        memset(expected, 0xa5, sizeof(expected));
        for (uint32_t slot = 0; slot < DRAWS; ++slot) {
            const uint32_t program = 1 + (slot / 8u) % 2u;
            const uint32_t hash = 100 + slot / 16u;
            const uint32_t count = slot / 8u % 3u == 0 ? 0u
                : slot / 8u % 3u == 1 ? 1u : RSX_FP_SNAPSHOT_MAX_CONSTANTS;
            if (slot % 4u == 0) constants[(slot / 4u) % 4u] ^= 0x7fc01234u;
            if (slot % 7u == 0) alpha[0] ^= 0x80000000u;
            const unsigned bytes = count * 16u;
            const int same = slot && program == previous_program && hash == previous_hash &&
                count == previous_count && !memcmp(previous_alpha, alpha, sizeof(alpha)) &&
                !memcmp(previous_constants, constants, bytes);
            if (!same) {
                owner = slot;
                unsigned char* dst = expected + slot * RSX_FP_SNAPSHOT_STRIDE;
                memcpy(dst, constants, bytes);
                memcpy(dst + (bytes ? bytes : 16u), alpha, sizeof(alpha));
            } else ++hits;
            const uint32_t got = rsx_fp_snapshot_record(&cache, program, hash, count,
                constants, alpha, slot, upload);
            assert(got == owner);
            assert(!memcmp(upload, expected, sizeof(upload)));
            previous_program = program; previous_hash = hash; previous_count = count;
            memcpy(previous_constants, constants, bytes);
            memcpy(previous_alpha, alpha, sizeof(alpha));
            ++checks;
        }
    }
    assert(hits > 0);
    printf("FP snapshot: %u draw comparisons, %u exact reuse hits\n", checks, hits);
    return 0;
}
