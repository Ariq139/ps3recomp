#ifndef PS3RECOMP_RSX_RAW_UPLOAD_CACHE_H
#define PS3RECOMP_RSX_RAW_UPLOAD_CACHE_H
#include "rsx_vertex_raw.h"
#include <stdlib.h>

#define RSX_RAW_UPLOAD_CACHE_SLOTS 16
#define RSX_RAW_UPLOAD_CACHE_SETS (RSX_RAW_UPLOAD_CACHE_SLOTS / 2u)
#define RSX_RAW_UPLOAD_CACHE_MAX_BYTES (512u * 1024u)
typedef struct {
    rsx_raw_vertex_plan plan;
    u8* snapshot;
    u32 capacity, offset, index_count;
    int valid;
} rsx_raw_upload_entry;
typedef struct {
    rsx_raw_upload_entry entries[RSX_RAW_UPLOAD_CACHE_SLOTS];
    u8 next[RSX_RAW_UPLOAD_CACHE_SETS];
    u64 secondary_hits;
} rsx_raw_upload_cache;

static void rsx_raw_upload_reset(rsx_raw_upload_cache* cache)
{
    for (u32 i = 0; i < RSX_RAW_UPLOAD_CACHE_SLOTS; ++i) cache->entries[i].valid = 0;
    memset(cache->next, 0, sizeof(cache->next));
}
static void rsx_raw_upload_destroy(rsx_raw_upload_cache* cache)
{
    for (u32 i = 0; i < RSX_RAW_UPLOAD_CACHE_SLOTS; ++i) free(cache->entries[i].snapshot);
    memset(cache, 0, sizeof(*cache));
}

static inline void rsx_raw_upload_write_packet(const rsx_raw_vertex_plan* plan,
    const u32* vertices, const u32* indices, u32 index_count, const u8* guest,
    void* destination, u32 bytes)
{
    rsx_raw_vertex_write(plan, vertices, guest, destination);
    if (index_count) memcpy((u8*)destination + plan->bytes, indices, index_count * 4u);
    if (bytes > plan->bytes + index_count * 4u)
        memset((u8*)destination + plan->bytes + index_count * 4u, 0,
               bytes - plan->bytes - index_count * 4u);
}

static inline int rsx_raw_upload_match(const rsx_raw_upload_entry* entry,
    const rsx_raw_vertex_plan* plan, const u32* vertices, const u32* indices,
    u32 index_count, const u8* guest)
{
    if (!entry->valid || entry->index_count != index_count ||
        memcmp(&entry->plan, plan, sizeof(*plan)) ||
        memcmp(entry->snapshot + RSX_RAW_VERTEX_HEADER_BYTES, vertices, plan->header[1] * 4u) ||
        (index_count && memcmp(entry->snapshot + plan->bytes, indices, index_count * 4u)))
        return 0;
    for (u32 i = 0; i < plan->range_count; ++i) {
        const rsx_raw_vertex_range* r = &plan->ranges[i];
        if (memcmp(entry->snapshot + r->destination, guest + r->source, r->size)) return 0;
    }
    return 1;
}

static inline u32 rsx_raw_upload_hash(const rsx_raw_vertex_plan* plan, u32 index_count)
{
    u32 hash = plan->header[1] ^ index_count;
    for (u32 i = 0; i < plan->range_count; ++i)
        hash = (hash * 16777619u) ^ plan->ranges[i].source ^ plan->ranges[i].size;
    return hash;
}

static inline u32 rsx_raw_upload_set(u32 hash)
{
    /* Aligned guest offsets have few useful low bits. Mix high bits before
     * selecting one of eight sets; the full plan and bytes remain the key. */
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    return hash & (RSX_RAW_UPLOAD_CACHE_SETS - 1u);
}

/* Cache entries refer to immutable upload offsets in the current submission.
 * Replacing an entry frees only CPU identity; never rewrite its old GPU bytes.
 * Two ways share the original 16-entry memory budget. Probe MRU first. */
static inline int rsx_raw_upload_reuse_mode(rsx_raw_upload_cache* cache,
    const rsx_raw_vertex_plan* plan, const u32* vertices, const u32* indices,
    u32 index_count, const u8* guest, u32 offset, void* destination,
    u32* reused_offset, int associative)
{
    const u32 bytes = plan->bytes + ((index_count * 4u + 15u) & ~15u);
    if (bytes > RSX_RAW_UPLOAD_CACHE_MAX_BYTES) {
        rsx_raw_upload_write_packet(plan, vertices, indices, index_count, guest, destination, bytes);
        *reused_offset = offset;
        return 0;
    }
    const u32 hash = rsx_raw_upload_hash(plan, index_count);
    u32 slot = hash % RSX_RAW_UPLOAD_CACHE_SLOTS;
    u32 set = 0;
    if (associative) {
        set = rsx_raw_upload_set(hash);
        const u32 lru = set * 2u + cache->next[set];
        const u32 mru = lru ^ 1u;
        if (rsx_raw_upload_match(&cache->entries[mru], plan, vertices, indices, index_count, guest)) {
            *reused_offset = cache->entries[mru].offset;
            return 1;
        }
        if (rsx_raw_upload_match(&cache->entries[lru], plan, vertices, indices, index_count, guest)) {
            cache->next[set] ^= 1u;
            ++cache->secondary_hits;
            *reused_offset = cache->entries[lru].offset;
            return 1;
        }
        slot = !cache->entries[mru].valid ? mru : lru;
    } else if (rsx_raw_upload_match(&cache->entries[slot], plan, vertices, indices, index_count, guest)) {
        *reused_offset = cache->entries[slot].offset;
        return 1;
    }

    rsx_raw_upload_entry* entry = &cache->entries[slot];
    entry->valid = 0;
    if (entry->capacity < bytes) {
        u8* snapshot = (u8*)realloc(entry->snapshot, bytes);
        if (!snapshot) {
            rsx_raw_upload_write_packet(plan, vertices, indices, index_count, guest, destination, bytes);
            *reused_offset = offset;
            return 0;
        }
        entry->snapshot = snapshot; entry->capacity = bytes;
    }
    rsx_raw_upload_write_packet(plan, vertices, indices, index_count, guest, entry->snapshot, bytes);
    memcpy(destination, entry->snapshot, bytes);
    entry->plan = *plan; entry->offset = offset;
    entry->index_count = index_count; entry->valid = 1;
    if (associative) cache->next[set] = (u8)((slot & 1u) ^ 1u);
    *reused_offset = offset;
    return 0;
}

/* Retain the original direct-mapped path for callers and A/B tests. */
static inline int rsx_raw_upload_reuse(rsx_raw_upload_cache* cache,
    const rsx_raw_vertex_plan* plan, const u32* vertices, const u32* indices,
    u32 index_count, const u8* guest, u32 offset, void* destination, u32* reused_offset)
{
    return rsx_raw_upload_reuse_mode(cache, plan, vertices, indices, index_count,
        guest, offset, destination, reused_offset, 0);
}
#endif
