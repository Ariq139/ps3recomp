#ifndef PS3RECOMP_SPU_REGISTRY_IMAGE_INDEX_H
#define PS3RECOMP_SPU_REGISTRY_IMAGE_INDEX_H
#include <stdint.h>

/* Included after spu_reg_entry is defined. Slots contain registration index
 * plus one, never a function pointer. First registration wins for every key.
 * One registration writer initializes immutable entries before release
 * publication; lookups accept only indices within their acquired count. */
static inline uint32_t spu_registry_pair_hash(uint32_t addr, int image)
{
    uint32_t h = addr ^ ((uint32_t)image * 0x9e3779b1u);
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15;
    h *= 0x846ca68bu; h ^= h >> 16;
    return h;
}
static inline int spu_registry_pair_insert(uint32_t* slots, uint32_t mask,
        const spu_reg_entry* entries, uint32_t index)
{
    const spu_reg_entry* e = &entries[index];
    uint32_t p = spu_registry_pair_hash(e->addr, e->image_id) & mask;
    for (uint32_t n = 0; n <= mask; ++n, p = (p + 1u) & mask) {
        const uint32_t link = __atomic_load_n(&slots[p], __ATOMIC_ACQUIRE);
        if (!link) {
            __atomic_store_n(&slots[p], index + 1u, __ATOMIC_RELEASE);
            return 1;
        }
        const spu_reg_entry* prior = &entries[link - 1u];
        if (prior->addr == e->addr && prior->image_id == e->image_id) return 1;
    }
    return 0;
}
static inline uint32_t spu_registry_pair_find(const uint32_t* slots, uint32_t mask,
        const spu_reg_entry* entries, uint32_t count, uint32_t addr, int image)
{
    uint32_t p = spu_registry_pair_hash(addr, image) & mask;
    for (uint32_t n = 0; n <= mask; ++n, p = (p + 1u) & mask) {
        const uint32_t link = __atomic_load_n(&slots[p], __ATOMIC_ACQUIRE);
        if (!link) return 0;
        if (link > count) continue;
        const spu_reg_entry* e = &entries[link - 1u];
        if (e->addr == addr && e->image_id == image) return link;
    }
    return 0;
}
/* image==0 is an any-image query in the dispatch API, and stays on the
 * original address chain. For other images choose the earliest of the
 * exact and zero-image matches, not the exact match unconditionally. */
static inline uint32_t spu_registry_pair_dispatch(const uint32_t* slots, uint32_t mask,
        const spu_reg_entry* entries, uint32_t count, uint32_t addr, int image)
{
    const uint32_t exact = spu_registry_pair_find(slots, mask, entries, count, addr, image);
    const uint32_t wild = spu_registry_pair_find(slots, mask, entries, count, addr, 0);
    return !exact || (wild && wild < exact) ? wild : exact;
}
#endif
