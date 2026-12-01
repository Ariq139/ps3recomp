#include "rsx_surface_membership.h"
#include <assert.h>
#include <stdio.h>

static uint32_t rng = 0x1289abefu;
static uint32_t next_u32(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static int scan(const uint32_t* pool, unsigned count, uint32_t key)
{
    if (!key) return 0;
    for (unsigned i = 0; i < count; ++i)
        if (pool[i] == key) return 1;
    return 0;
}

int main(void)
{
    rsx_surface_membership set;
    rsx_surface_membership_reset(&set);
    assert(rsx_surface_membership_maybe_contains(NULL, 42));
    assert(!rsx_surface_membership_maybe_contains(&set, 42));
    assert(!rsx_surface_membership_maybe_contains(&set, 0));
    rsx_surface_membership_add(&set, UINT32_MAX);
    assert(rsx_surface_membership_maybe_contains(&set, UINT32_MAX));
    rsx_surface_membership_reset(&set);
    uint32_t pool[64] = {0};
    unsigned checks = 0;
    for (unsigned phase = 0; phase < 4096; ++phase) {
        unsigned changed = next_u32() % 64u;
        pool[changed] = (next_u32() & 3u) ? ((next_u32() & 0x3ffu) << 12) : 0;
        /* Duplicate addresses model depth surfaces with different layouts. */
        if ((phase & 7u) == 0) pool[(changed + 1u) % 64u] = pool[changed];
        rsx_surface_membership_reset(&set);
        for (unsigned i = 0; i < 64; ++i) rsx_surface_membership_add(&set, pool[i]);
        assert(!set.saturated);
        for (unsigned i = 0; i < 256; ++i) {
            uint32_t key = i < 64 ? pool[i] : ((next_u32() & 0x3ffu) << 12);
            assert(rsx_surface_membership_maybe_contains(&set, key) == scan(pool, 64, key));
            ++checks;
        }
    }
    /* Force an entire bucket collision chain, then test overflow fail-open. */
    rsx_surface_membership_reset(&set);
    uint32_t colliding[64];
    unsigned found = 0;
    for (uint32_t key = 1; found < 64; ++key)
        if (rsx_surface_membership_bucket(key) == 127u) {
            colliding[found++] = key;
            rsx_surface_membership_add(&set, key);
        }
    for (unsigned i = 0; i < 64; ++i)
        assert(rsx_surface_membership_maybe_contains(&set, colliding[i]));
    assert(!rsx_surface_membership_maybe_contains(&set, 0));
    rsx_surface_membership_reset(&set);
    for (uint32_t key = 1; key <= RSX_SURFACE_MEMBERSHIP_CAPACITY; ++key)
        rsx_surface_membership_add(&set, key);
    assert(!set.saturated);
    assert(!rsx_surface_membership_maybe_contains(&set, 0x12345678u));
    rsx_surface_membership_add(&set, RSX_SURFACE_MEMBERSHIP_CAPACITY + 1u);
    assert(set.saturated);
    assert(rsx_surface_membership_maybe_contains(&set, 0x12345678u));
    printf("surface membership: %u comparisons passed\n", checks);
    return 0;
}
