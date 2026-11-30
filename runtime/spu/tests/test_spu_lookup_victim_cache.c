#include "spu_lookup_victim_cache.h"
#include <assert.h>
#include <stdio.h>

struct spu_reg_entry { int tag; };
static const struct spu_reg_entry a = {1}, b = {2};
enum { slots = 256, mask = slots - 1 };
static spu_lookup_cache_entry primary[slots];
#if PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE
static spu_lookup_cache_entry victim[slots];
#endif
static unsigned walks;

static unsigned primary_index(uint32_t addr, int image)
{
    return ((addr >> 2) ^ ((uint32_t)image * 0x9E3779B1u)) & mask;
}
static const struct spu_reg_entry* lookup(uint32_t epoch, uint32_t addr, int image,
    const struct spu_reg_entry* expected)
{
    spu_lookup_cache_entry* p = &primary[primary_index(addr, image)];
    if (spu_lookup_cache_matches(p, epoch, addr, image)) return p->match;
#if PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE
    const spu_lookup_cache_entry* hit = spu_lookup_victim_probe(victim, mask, p, epoch, addr, image);
    if (hit) return hit->match;
#endif
    ++walks;
    *p = (spu_lookup_cache_entry){epoch, addr, image, expected};
    return expected;
}
int main(void)
{
    const uint32_t x = 0x80, y = 0x480, z = 0x880;
    assert(primary_index(x, 7) == primary_index(y, 7));
    assert(spu_lookup_victim_index(x, 7, mask) != spu_lookup_victim_index(y, 7, mask));
    assert(lookup(1, x, 7, &a) == &a);
    assert(lookup(1, y, 7, &b) == &b);
    assert(lookup(1, z, 7, NULL) == NULL);
    const unsigned warm = walks;
    for (unsigned i = 0; i < 1000; ++i) {
        assert(lookup(1, x, 7, &a) == &a);
        assert(lookup(1, y, 7, &b) == &b);
        assert(lookup(1, z, 7, NULL) == NULL);
    }
#if PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE
    assert(walks == warm);
#else
    assert(walks == warm + 3000);
#endif
    /* A new registration must invalidate positive and negative results. */
    assert(lookup(2, z, 7, &a) == &a);
    assert(lookup(2, x, 7, &b) == &b);
    assert(lookup(2, y, 7, NULL) == NULL);
    assert(lookup(2, z, 8, NULL) == NULL);
    assert(lookup(2, z, 7, &a) == &a);
    /* Force a victim bucket collision: equality still checks the full key. */
    for (uint32_t addr = 0; addr < 0x40000u; addr += 4) {
        const int image = (int)(addr >> 12) - 8;
        const struct spu_reg_entry* expected = (addr & 8) ? &a : (addr & 4) ? &b : NULL;
        assert(lookup(3, addr, image, expected) == expected);
        assert(lookup(3, addr, image, expected) == expected);
    }
    puts("SPU victim cache: positive/negative collision reuse, epoch and image keys passed");
    return 0;
}
