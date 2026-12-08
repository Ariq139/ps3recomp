#ifndef PS3RECOMP_RSX_SAMPLER_TABLE_INDEX_H
#define PS3RECOMP_RSX_SAMPLER_TABLE_INDEX_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* In-memory sampler table identity is always checked with memcmp.
 * Hash full 64-bit chunks via memcpy (no alignment/aliasing assumption),
 * with length and exact byte tail. Not a persisted cache format. */
static inline uint64_t rsx_sampler_table_hash(const void* key, size_t bytes)
{
    const uint8_t* p=(const uint8_t*)key;
    uint64_t h=UINT64_C(0x9e3779b97f4a7c15) ^ (uint64_t)bytes;
    while (bytes>=8u) {
        uint64_t word;
        memcpy(&word,p,sizeof(word));
        h ^= word;
        h *= UINT64_C(0x9e3779b185ebca87);
        h ^= h >> 29;
        p+=8;bytes-=8;
    }
    while (bytes--) {
        h ^= *p++;
        h *= UINT64_C(0x100000001b3);
    }
    h ^= h >> 33;
    h *= UINT64_C(0xff51afd7ed558ccd);
    return h ^ (h >> 33);
}

/* Append-only within a submission. Entries refer to immutable descriptor
 * tables, not resource pointers. A hash hit always requires exact bytes. */
#define RSX_SAMPLER_INDEX_BUCKETS 256u
#define RSX_SAMPLER_INDEX_MAX_TABLES 128u
typedef struct {
    uint16_t slots[RSX_SAMPLER_INDEX_BUCKETS];
    int disabled;
} rsx_sampler_table_index;

static inline void rsx_sampler_index_reset(rsx_sampler_table_index* index)
{
    memset(index, 0, sizeof(*index));
}

static inline uint32_t rsx_sampler_index_bucket(uint64_t hash)
{
    hash ^= hash >> 33;
    hash *= UINT64_C(0xff51afd7ed558ccd);
    hash ^= hash >> 33;
    return (uint32_t)hash & (RSX_SAMPLER_INDEX_BUCKETS - 1u);
}

/* Return -2 if the caller must use its original linear scan. */
static inline int rsx_sampler_index_find(const rsx_sampler_table_index* index,
    uint64_t hash, const uint64_t* hashes, const void* tables, size_t stride,
    uint32_t count, const void* key, uint32_t* probes)
{
    *probes = 0;
    if (index->disabled || count > RSX_SAMPLER_INDEX_MAX_TABLES) return -2;
    uint32_t bucket = rsx_sampler_index_bucket(hash);
    for (uint32_t n = 0; n < RSX_SAMPLER_INDEX_BUCKETS; ++n) {
        const uint32_t link = index->slots[bucket];
        ++*probes;
        if (!link) return -1;
        if (link > count) return -2;
        const uint32_t slot = link - 1u;
        if (hashes[slot] == hash &&
            !memcmp((const uint8_t*)tables + (size_t)slot * stride, key, stride))
            return (int)slot;
        bucket = (bucket + 1u) & (RSX_SAMPLER_INDEX_BUCKETS - 1u);
    }
    return -2;
}

static inline void rsx_sampler_index_add(rsx_sampler_table_index* index,
                                         uint64_t hash, uint32_t slot)
{
    if (index->disabled) return;
    if (slot >= RSX_SAMPLER_INDEX_MAX_TABLES) { index->disabled = 1; return; }
    uint32_t bucket = rsx_sampler_index_bucket(hash);
    for (uint32_t n = 0; n < RSX_SAMPLER_INDEX_BUCKETS; ++n) {
        if (!index->slots[bucket]) {
            index->slots[bucket] = (uint16_t)(slot + 1u);
            return;
        }
        bucket = (bucket + 1u) & (RSX_SAMPLER_INDEX_BUCKETS - 1u);
    }
    index->disabled = 1;
}
#endif
