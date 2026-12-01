#ifndef PS3RECOMP_RSX_SAMPLER_DRAW_CACHE_H
#define PS3RECOMP_RSX_SAMPLER_DRAW_CACHE_H
#include <stdint.h>
#include <string.h>

#define RSX_SAMPLER_DRAW_UNITS 16u
#define RSX_SAMPLER_DRAW_RECENT 8u

/* Only inputs to sampler translation. The caller zeroes the entire key,
 * including inactive registers and padding, before filling it. */
typedef struct {
    uint64_t compare;
    uint8_t normal[RSX_SAMPLER_DRAW_UNITS], shadow[RSX_SAMPLER_DRAW_UNITS], legacy;
    uint32_t filter[RSX_SAMPLER_DRAW_UNITS], address[RSX_SAMPLER_DRAW_UNITS],
        control0[RSX_SAMPLER_DRAW_UNITS], border[RSX_SAMPLER_DRAW_UNITS],
        shadow_enabled[RSX_SAMPLER_DRAW_UNITS];
} rsx_sampler_draw_key;

typedef struct {
    rsx_sampler_draw_key key;
    uint32_t owner;
    int valid;
} rsx_sampler_draw_entry;

typedef struct {
    rsx_sampler_draw_entry entries[RSX_SAMPLER_DRAW_RECENT];
    uint32_t next, last;
} rsx_sampler_draw_cache;

/* Descriptor owners are submission-local. Do not retain any across reset. */
static inline void rsx_sampler_draw_cache_reset(rsx_sampler_draw_cache* cache)
{
    for (unsigned i = 0; i < RSX_SAMPLER_DRAW_RECENT; ++i)
        cache->entries[i].valid = 0;
    cache->next = cache->last = 0;
}

/* Keep the old one-entry behavior when recent is disabled. The most
 * recently hit key is always checked first. No partial-key identity. */
static inline int rsx_sampler_draw_cache_find(rsx_sampler_draw_cache* cache,
    const rsx_sampler_draw_key* key, uint32_t table_count, int recent,
    uint32_t* owner)
{
    const unsigned count = recent ? RSX_SAMPLER_DRAW_RECENT : 1u;
    for (unsigned probe = 0; probe < count; ++probe) {
        const unsigned i = (cache->last + probe) & (count - 1u);
        const rsx_sampler_draw_entry* e = &cache->entries[i];
        if (e->valid && e->owner < table_count &&
            !memcmp(&e->key, key, sizeof(*key))) {
            cache->last = i;
            *owner = e->owner;
            return 1;
        }
    }
    return 0;
}

static inline void rsx_sampler_draw_cache_store(rsx_sampler_draw_cache* cache,
    const rsx_sampler_draw_key* key, uint32_t owner, int recent)
{
    const unsigned count = recent ? RSX_SAMPLER_DRAW_RECENT : 1u;
    const unsigned i = cache->next & (count - 1u);
    rsx_sampler_draw_entry* e = &cache->entries[i];
    memcpy(&e->key, key, sizeof(*key));
    e->owner = owner;
    e->valid = 1;
    cache->last = i;
    cache->next = (i + 1u) & (count - 1u);
}
#endif
