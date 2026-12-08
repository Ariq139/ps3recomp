#include "rsx_sampler_table_index.h"
#include <assert.h>
#include <stdio.h>

#define N RSX_SAMPLER_INDEX_MAX_TABLES
#define WORDS 32u
static uint32_t rng = 0xf3412379u;
static uint32_t random_u32(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}
static int linear(uint64_t hash, const uint64_t* hashes,
    const uint32_t tables[N][WORDS], uint32_t count, const uint32_t* key)
{
    for (uint32_t i = 0; i < count; ++i)
        if (hashes[i] == hash && !memcmp(tables[i], key, sizeof(tables[i]))) return (int)i;
    return -1;
}

int main(void)
{
    rsx_sampler_table_index index;
    uint64_t hashes[N];
    uint32_t tables[N][WORDS], key[WORDS], count, probes;
    unsigned checks = 0;
    for (unsigned batch = 0; batch < 256; ++batch) {
        rsx_sampler_index_reset(&index);
        count = 0;
        for (unsigned step = 0; step < 1024; ++step) {
            uint64_t hash;
            if (count && random_u32() % 3u) {
                uint32_t slot = random_u32() % count;
                hash = hashes[slot];
                memcpy(key, tables[slot], sizeof(key));
                if (random_u32() % 7u == 0) key[0] ^= 1u;
            } else {
                for (unsigned i = 0; i < WORDS; ++i) key[i] = random_u32();
                /* Same full hash, aligned low bits, and random hashes. */
                hash = batch % 3u == 0 ? 7u : batch % 3u == 1 ?
                    (uint64_t)(random_u32() & 31u) << 32 : random_u32();
            }
            int expected = linear(hash, hashes, tables, count, key);
            int actual = rsx_sampler_index_find(&index, hash, hashes, tables,
                sizeof(tables[0]), count, key, &probes);
            assert(actual == expected && probes <= RSX_SAMPLER_INDEX_BUCKETS);
            ++checks;
            if (expected < 0 && count < N) {
                hashes[count] = hash;
                memcpy(tables[count], key, sizeof(key));
                rsx_sampler_index_add(&index, hash, count++);
            }
        }
        assert(count == N);
        assert(!index.disabled);
        rsx_sampler_index_add(&index, 0, N);
        assert(rsx_sampler_index_find(&index, 0, hashes, tables,
            sizeof(tables[0]), count, key, &probes) == -2);
    }
    /* Actual chunk hash, including unaligned input and every byte tail.
     * Identity is exact comparison, not an assumption of collision freedom. */
    uint8_t raw[65],copy[66];
    for (unsigned i=0;i<sizeof(raw);++i) raw[i]=(uint8_t)random_u32();
    memcpy(copy+1,raw,sizeof(raw));
    for (size_t n=0;n<=sizeof(raw);++n) {
        const uint64_t h=rsx_sampler_table_hash(raw,n);
        assert(h==rsx_sampler_table_hash(copy+1,n));
        for(size_t i=0;i<n;++i) {
            copy[i+1]^=1;
            const uint64_t changed=rsx_sampler_table_hash(copy+1,n);
            assert(changed!=h);
            copy[i+1]^=1;
        }
    }
    printf("sampler table index: %u exact lookup comparisons passed\n", checks);
    return 0;
}
