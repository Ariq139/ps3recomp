#ifndef PS3RECOMP_RSX_RAW_UPLOAD_CACHE_H
#define PS3RECOMP_RSX_RAW_UPLOAD_CACHE_H
#include "rsx_vertex_raw.h"
#include <stdlib.h>

#define RSX_RAW_UPLOAD_CACHE_SLOTS 16
#define RSX_RAW_UPLOAD_CACHE_SETS (RSX_RAW_UPLOAD_CACHE_SLOTS / 2u)
#define RSX_RAW_UPLOAD_CACHE_MAX_SLOTS 64u
#define RSX_RAW_UPLOAD_CACHE_MAX_BYTES (512u * 1024u)
#define RSX_RAW_UPLOAD_CURRENT 1
#define RSX_RAW_UPLOAD_PRIOR 2
typedef struct {
    rsx_raw_vertex_plan plan;
    u8* snapshot;
    u32 capacity, offset, index_count;
    const u8* guest_identity;
    u64 watch_epoch[16];
    int valid;
} rsx_raw_upload_entry;
typedef struct {
    rsx_raw_upload_entry entries[RSX_RAW_UPLOAD_CACHE_MAX_SLOTS];
    u8 next[RSX_RAW_UPLOAD_CACHE_MAX_SLOTS / 2u];
    u64 secondary_hits;
    u32 slots;
    /* Optional exact page-generation contract. A shared failure latch
     * disables trust across every submission slot for this backend. */
    u64 (*watch_arm)(const u8*,u32);
    int (*watch_clean)(const u8*,u32,u64);
    int* watch_failed;
    u64 watch_checks, watch_hits, watch_audits;
} rsx_raw_upload_cache;

static inline u32 rsx_raw_upload_slots(const rsx_raw_upload_cache* cache)
{
    return cache->slots ? cache->slots : RSX_RAW_UPLOAD_CACHE_SLOTS;
}

static void rsx_raw_upload_reset(rsx_raw_upload_cache* cache)
{
    for (u32 i = 0; i < rsx_raw_upload_slots(cache); ++i) cache->entries[i].valid = 0;
    memset(cache->next, 0, sizeof(cache->next));
}
/* Call only after acquiring the same buffer half and waiting for its fence.
 * Prior entries not consumed in the last submission are discarded. */
static inline void rsx_raw_upload_rollover(rsx_raw_upload_cache* cache)
{
    for (u32 i = 0; i < rsx_raw_upload_slots(cache); ++i) {
        rsx_raw_upload_entry* e = &cache->entries[i];
        e->valid = e->valid == RSX_RAW_UPLOAD_CURRENT ? RSX_RAW_UPLOAD_PRIOR : 0;
    }
}
static void rsx_raw_upload_destroy(rsx_raw_upload_cache* cache)
{
    for (u32 i = 0; i < RSX_RAW_UPLOAD_CACHE_MAX_SLOTS; ++i) free(cache->entries[i].snapshot);
    memset(cache, 0, sizeof(*cache));
}

/* Configure only at backend initialization / between submissions. Offsets
 * from the preceding configuration must never survive a capacity change. */
static inline void rsx_raw_upload_configure(rsx_raw_upload_cache* cache, u32 slots)
{
    if (slots != 32u && slots != 64u) slots = RSX_RAW_UPLOAD_CACHE_SLOTS;
    if (rsx_raw_upload_slots(cache) != slots) rsx_raw_upload_destroy(cache);
    cache->slots = slots;
    rsx_raw_upload_reset(cache);
}

static inline u64 rsx_raw_upload_snapshot_bytes(const rsx_raw_upload_cache* cache)
{
    u64 bytes = 0;
    for (u32 i = 0; i < rsx_raw_upload_slots(cache); ++i) bytes += cache->entries[i].capacity;
    return bytes;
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

static inline int rsx_raw_upload_match_tracked(rsx_raw_upload_cache* cache,
    const rsx_raw_upload_entry* entry,
    const rsx_raw_vertex_plan* plan, const u32* vertices, const u32* indices,
    u32 index_count, const u8* guest)
{
    if (!entry->valid || entry->index_count != index_count ||
        memcmp(&entry->plan, plan, sizeof(*plan)) ||
        memcmp(entry->snapshot + RSX_RAW_VERTEX_HEADER_BYTES, vertices, plan->header[1] * 4u) ||
        (index_count && memcmp(entry->snapshot + plan->bytes, indices, index_count * 4u)))
        return 0;
    const int tracking = cache && cache->watch_clean && cache->watch_failed &&
        !*cache->watch_failed && entry->guest_identity == guest;
    for (u32 i = 0; i < plan->range_count; ++i) {
        const rsx_raw_vertex_range* r = &plan->ranges[i];
        const u8* source = guest + r->source;
        const int clean = tracking && entry->watch_epoch[i] &&
            cache->watch_clean(source, r->size, entry->watch_epoch[i]);
        if (clean) {
            if ((cache->watch_checks++ & 15u) != 0) {
                ++cache->watch_hits;
                continue;
            }
            ++cache->watch_audits;
        }
        if (memcmp(entry->snapshot + r->destination, source, r->size)) {
            if (clean && cache->watch_clean(source, r->size, entry->watch_epoch[i]))
                *cache->watch_failed = 1;
            return 0;
        }
    }
    return 1;
}

static inline int rsx_raw_upload_match(const rsx_raw_upload_entry* entry,
    const rsx_raw_vertex_plan* plan, const u32* vertices, const u32* indices,
    u32 index_count, const u8* guest)
{
    return rsx_raw_upload_match_tracked(NULL,entry,plan,vertices,indices,index_count,guest);
}

/* A prior packet may be retained only at the current monotonic allocation
 * cursor: earlier writes cannot overlap it and the caller will reserve its
 * entire range just as for a fresh upload. No gaps, new GPU buffers or reads
 * from write-combined upload memory. Current hits consume no new space. */
static inline int rsx_raw_upload_try_hit_tracked(rsx_raw_upload_cache* cache,
    rsx_raw_upload_entry* e,
    const rsx_raw_vertex_plan* plan, const u32* vertices, const u32* indices,
    u32 index_count, const u8* guest, u32 offset, u32* reused_offset)
{
    if (e->valid == RSX_RAW_UPLOAD_PRIOR && e->offset != offset) return 0;
    if (!rsx_raw_upload_match_tracked(cache, e, plan, vertices, indices, index_count, guest)) return 0;
    const int hit = e->valid;
    e->valid = RSX_RAW_UPLOAD_CURRENT;
    *reused_offset = e->offset;
    return hit;
}

static inline int rsx_raw_upload_try_hit(rsx_raw_upload_entry* e,
    const rsx_raw_vertex_plan* plan, const u32* vertices, const u32* indices,
    u32 index_count, const u8* guest, u32 offset, u32* reused_offset)
{
    return rsx_raw_upload_try_hit_tracked(NULL,e,plan,vertices,indices,index_count,guest,offset,reused_offset);
}

static inline u32 rsx_raw_upload_hash(const rsx_raw_vertex_plan* plan, u32 index_count)
{
    u32 hash = plan->header[1] ^ index_count;
    for (u32 i = 0; i < plan->range_count; ++i)
        hash = (hash * 16777619u) ^ plan->ranges[i].source ^ plan->ranges[i].size;
    return hash;
}

static inline u32 rsx_raw_upload_set_count(u32 hash, u32 slots)
{
    /* Aligned guest offsets have few useful low bits. Mix high bits before
     * selecting a set; the full plan and bytes remain the key. */
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    return hash & (slots / 2u - 1u);
}

static inline u32 rsx_raw_upload_set(u32 hash)
{
    return rsx_raw_upload_set_count(hash, RSX_RAW_UPLOAD_CACHE_SLOTS);
}

/* Cache entries refer to immutable upload offsets in the current submission.
 * Replacing an entry frees only CPU identity; never rewrite its old GPU bytes.
 * Two ways share the configured entry budget. Probe MRU first. */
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
    const u32 slots = rsx_raw_upload_slots(cache);
    u32 slot = hash & (slots - 1u);
    u32 set = 0;
    if (associative) {
        set = rsx_raw_upload_set_count(hash, slots);
        const u32 lru = set * 2u + cache->next[set];
        const u32 mru = lru ^ 1u;
        int hit = rsx_raw_upload_try_hit_tracked(cache, &cache->entries[mru], plan, vertices, indices,
            index_count, guest, offset, reused_offset);
        if (hit) return hit;
        hit = rsx_raw_upload_try_hit_tracked(cache, &cache->entries[lru], plan, vertices, indices,
            index_count, guest, offset, reused_offset);
        if (hit) {
            cache->next[set] ^= 1u;
            ++cache->secondary_hits;
            return hit;
        }
        slot = !cache->entries[mru].valid ? mru : lru;
    } else {
        const int hit = rsx_raw_upload_try_hit_tracked(cache, &cache->entries[slot], plan, vertices, indices,
            index_count, guest, offset, reused_offset);
        if (hit) return hit;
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
    const int watching = cache->watch_arm && cache->watch_clean &&
        cache->watch_failed && !*cache->watch_failed;
    entry->guest_identity = watching ? guest : NULL;
    if (watching) {
        memset(entry->watch_epoch,0,sizeof(entry->watch_epoch));
        for (u32 i=0;i<plan->range_count;++i) {
            const rsx_raw_vertex_range* r=&plan->ranges[i];
            if (r->size>=4096u)
                entry->watch_epoch[i]=cache->watch_arm(guest+r->source,r->size);
        }
    }
    rsx_raw_upload_write_packet(plan, vertices, indices, index_count, guest, entry->snapshot, bytes);
    if (watching) {
        for (u32 i=0;i<plan->range_count;++i) {
            const rsx_raw_vertex_range* r=&plan->ranges[i];
            if (entry->watch_epoch[i] &&
                !cache->watch_clean(guest+r->source,r->size,entry->watch_epoch[i]))
                entry->watch_epoch[i]=0;
        }
    }
    memcpy(destination, entry->snapshot, bytes);
    entry->plan = *plan; entry->offset = offset;
    entry->index_count = index_count; entry->valid = RSX_RAW_UPLOAD_CURRENT;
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
