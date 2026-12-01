#include "rsx_sampler_draw_cache.h"
#include <assert.h>
#include <stdio.h>

static uint32_t rng = 0x28c472dfu;
static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static rsx_sampler_draw_key make_key(uint32_t value)
{
    rsx_sampler_draw_key k;
    memset(&k, 0, sizeof(k));
    k.compare = (uint64_t)value << 32 | value;
    for (unsigned i = 0; i < RSX_SAMPLER_DRAW_UNITS; ++i) {
        k.normal[i] = (uint8_t)i;
        k.shadow[i] = 0xff;
        k.filter[i] = value * (i + 1u);
        k.address[i] = value ^ i;
        k.control0[i] = value + i;
        k.border[i] = value * 3u + i;
        k.shadow_enabled[i] = (value + i) & 1u;
    }
    return k;
}

int main(void)
{
    rsx_sampler_draw_cache cache = {0};
    uint32_t owner = 0;
    rsx_sampler_draw_key key;
    for (int recent = 0; recent <= 1; ++recent) {
        const unsigned count = recent ? RSX_SAMPLER_DRAW_RECENT : 1u;
        rsx_sampler_draw_cache_reset(&cache);
        for (unsigned i = 0; i < count; ++i) {
            key = make_key(i);
            assert(!rsx_sampler_draw_cache_find(&cache, &key, 128, recent, &owner));
            rsx_sampler_draw_cache_store(&cache, &key, i, recent);
        }
        for (unsigned i = 0; i < count; ++i) {
            key = make_key(i);
            assert(rsx_sampler_draw_cache_find(&cache, &key, 128, recent, &owner) && owner == i);
            assert(!rsx_sampler_draw_cache_find(&cache, &key, i, recent, &owner));
            key.border[15] ^= 1u;
            assert(!rsx_sampler_draw_cache_find(&cache, &key, 128, recent, &owner));
        }
        key = make_key(count);
        rsx_sampler_draw_cache_store(&cache, &key, count, recent);
        key = make_key(0);
        assert(!rsx_sampler_draw_cache_find(&cache, &key, 128, recent, &owner));
        rsx_sampler_draw_cache_reset(&cache);
        for (unsigned i = 0; i <= count; ++i) {
            key = make_key(i);
            assert(!rsx_sampler_draw_cache_find(&cache, &key, 128, recent, &owner));
        }
    }
    unsigned comparisons = 0;
    for (int recent = 0; recent <= 1; ++recent) {
        const unsigned count = recent ? RSX_SAMPLER_DRAW_RECENT : 1u;
        uint32_t identities[RSX_SAMPLER_DRAW_RECENT] = {0};
        uint32_t owners[RSX_SAMPLER_DRAW_RECENT] = {0};
        int valid[RSX_SAMPLER_DRAW_RECENT] = {0};
        unsigned next = 0;
        rsx_sampler_draw_cache_reset(&cache);
        for (unsigned i = 0; i < 100000; ++i) {
            if (!(i % 257u)) {
                rsx_sampler_draw_cache_reset(&cache);
                memset(valid, 0, sizeof(valid));
                next = 0;
            }
            const uint32_t id = rnd() % 24u;
            const uint32_t table_count = 1u + rnd() % 128u;
            key = make_key(id);
            int expected = 0;
            uint32_t expected_owner = 0;
            for (unsigned j = 0; j < count; ++j)
                if (valid[j] && identities[j] == id && owners[j] < table_count) {
                    expected = 1;
                    expected_owner = owners[j];
                    break;
                }
            const int actual = rsx_sampler_draw_cache_find(&cache, &key, table_count, recent, &owner);
            assert(actual == expected);
            /* Multiple entries with the same key can occur only in this
             * artificial varying-table-count test; any valid owner is OK. */
            if (actual) {
                int found = 0;
                for (unsigned j = 0; j < count; ++j)
                    if (valid[j] && identities[j] == id && owners[j] == owner && owner < table_count)
                        found = 1;
                assert(found);
                (void)expected_owner;
            } else {
                uint32_t slot = rnd() % table_count;
                rsx_sampler_draw_cache_store(&cache, &key, slot, recent);
                valid[next] = 1; identities[next] = id; owners[next] = slot;
                next = (next + 1u) % count;
            }
            ++comparisons;
        }
    }
    printf("sampler draw cache: %u exact lookup comparisons passed\n", comparisons);
    return 0;
}
