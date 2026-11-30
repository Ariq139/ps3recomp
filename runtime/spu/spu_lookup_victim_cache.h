#ifndef PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE_H
#define PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE_H

#include <stdint.h>
#include <stddef.h>

#ifndef PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE
#define PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE 0
#endif

/* Called only after a miss in the primary registry cache. The victim table
 * retains evicted entries (including cached NULL results) in a differently
 * indexed bucket. Keep the primary hit path and registration order intact. */
struct spu_reg_entry;
typedef struct {
    uint32_t epoch, addr;
    int image_id;
    const struct spu_reg_entry* match;
} spu_lookup_cache_entry;

static inline uint32_t spu_lookup_victim_index(uint32_t addr, int image_id, uint32_t mask)
{
    /* A 256-entry primary cache otherwise aliases LS addresses 1 KiB apart.
     * Fold upper word-address bits before selecting the victim bucket. */
    const uint32_t word = addr >> 2;
    return (word ^ (word >> 8) ^ ((uint32_t)image_id * 0x9E3779B1u)) & mask;
}

static inline int spu_lookup_cache_matches(const spu_lookup_cache_entry* entry,
    uint32_t epoch, uint32_t addr, int image_id)
{
    return entry->epoch == epoch && entry->addr == addr && entry->image_id == image_id;
}

static inline const spu_lookup_cache_entry* spu_lookup_victim_probe(
    spu_lookup_cache_entry* victim, uint32_t mask, const spu_lookup_cache_entry* primary,
    uint32_t epoch, uint32_t addr, int image_id)
{
    /* An unoccupied or stale primary cannot have displaced a live entry
     * for this bucket. Registration invalidates both tables by epoch. */
    if (primary->epoch != epoch) return NULL;
    const spu_lookup_cache_entry* hit = &victim[spu_lookup_victim_index(addr, image_id, mask)];
    if (spu_lookup_cache_matches(hit, epoch, addr, image_id)) return hit;
    /* Keep a victim hit in the victim table. Swapping on every hit would
     * make alternation between two colliding addresses write both tables. */
    victim[spu_lookup_victim_index(primary->addr, primary->image_id, mask)] = *primary;
    return NULL;
}
#endif
