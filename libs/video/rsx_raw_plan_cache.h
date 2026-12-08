#ifndef PS3RECOMP_RSX_RAW_PLAN_CACHE_H
#define PS3RECOMP_RSX_RAW_PLAN_CACHE_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* CPU-only preparation snapshots. Never stores a guest pointer or a GPU
 * allocation offset as reusable output. The caller keys every plan input
 * and still validates vertex payload bytes through the raw upload cache. */
#define RSX_RAW_PLAN_CACHE_SLOTS 8u
#define RSX_RAW_PLAN_CACHE_MAX_BYTES (256u * 1024u)
#define RSX_RAW_PLAN_CACHE_MAX_IDS 16384u

typedef struct {
    uint8_t* storage;
    size_t capacity, key_bytes, input_bytes, plan_bytes, ids_offset;
    uint32_t count, dense_count;
    int prepared;
} rsx_raw_plan_cache_entry;
typedef struct {
    rsx_raw_plan_cache_entry entries[RSX_RAW_PLAN_CACHE_SLOTS];
    unsigned next;
} rsx_raw_plan_cache;

static inline void rsx_raw_plan_cache_destroy(rsx_raw_plan_cache* c)
{
    for (unsigned i = 0; i < RSX_RAW_PLAN_CACHE_SLOTS; ++i) free(c->entries[i].storage);
    memset(c, 0, sizeof(*c));
}

/* A view borrows aligned immutable arrays only until the next cache
 * mutation. The renderer consumes them synchronously before any store. */
typedef struct {
    const uint32_t* ids;
    const uint32_t* dense;
    uint32_t dense_count;
} rsx_raw_plan_view;

static inline int rsx_raw_plan_cache_lookup_view(const rsx_raw_plan_cache* c,
    const void* key, size_t key_bytes, const void* input, size_t input_bytes,
    void* plan, size_t plan_bytes, rsx_raw_plan_view* view, uint32_t count)
{
    if (!count || count > RSX_RAW_PLAN_CACHE_MAX_IDS) return 0;
    for (unsigned i = 0; i < RSX_RAW_PLAN_CACHE_SLOTS; ++i) {
        const rsx_raw_plan_cache_entry* e = &c->entries[i];
        if (!e->prepared || e->key_bytes != key_bytes || e->input_bytes != input_bytes ||
            e->plan_bytes != plan_bytes || e->count != count) continue;
        const uint8_t* p = e->storage;
        if (memcmp(p, key, key_bytes) || (input_bytes && memcmp(p+key_bytes, input, input_bytes))) continue;
        p += key_bytes + input_bytes;
        memcpy(plan, p, plan_bytes);
        view->ids = (const uint32_t*)(e->storage + e->ids_offset);
        view->dense = e->dense_count ? view->ids + count : NULL;
        view->dense_count = e->dense_count;
        return e->prepared;
    }
    return 0;
}

static inline int rsx_raw_plan_cache_lookup(const rsx_raw_plan_cache* c,
    const void* key, size_t key_bytes, const void* input, size_t input_bytes,
    void* plan, size_t plan_bytes, uint32_t* ids, uint32_t* dense, uint32_t count)
{
    rsx_raw_plan_view view;
    const int prepared = rsx_raw_plan_cache_lookup_view(c, key, key_bytes, input,
        input_bytes, plan, plan_bytes, &view, count);
    if (!prepared) return 0;
    memcpy(ids, view.ids, (size_t)count * sizeof(*ids));
    if (view.dense_count) memcpy(dense, view.dense, (size_t)view.dense_count * sizeof(*dense));
    return prepared;
}

static inline int rsx_raw_plan_cache_store(rsx_raw_plan_cache* c,
    const void* key, size_t key_bytes, const void* input, size_t input_bytes,
    const void* plan, size_t plan_bytes, const uint32_t* ids, const uint32_t* dense,
    uint32_t count, uint32_t dense_count, int prepared)
{
    const size_t limit = RSX_RAW_PLAN_CACHE_MAX_BYTES;
    if (!count || count > RSX_RAW_PLAN_CACHE_MAX_IDS || dense_count > count ||
        (prepared != 1 && prepared != 2) || (prepared == 2) != (dense_count != 0) ||
        key_bytes > limit || input_bytes > limit || plan_bytes > limit) return 0;
    const size_t ids_offset = (key_bytes + input_bytes + plan_bytes + 3u) & ~(size_t)3u;
    const size_t bytes = ids_offset + ((size_t)count + dense_count) * sizeof(uint32_t);
    if (bytes > limit) return 0;
    rsx_raw_plan_cache_entry* e = &c->entries[c->next % RSX_RAW_PLAN_CACHE_SLOTS];
    if (bytes > e->capacity) {
        uint8_t* grown = (uint8_t*)realloc(e->storage, bytes);
        if (!grown) return 0;
        e->storage = grown; e->capacity = bytes;
    }
    uint8_t* p = e->storage;
    memcpy(p, key, key_bytes); p += key_bytes;
    if (input_bytes) memcpy(p, input, input_bytes);
    p += input_bytes;
    memcpy(p, plan, plan_bytes);
    p = e->storage + ids_offset;
    memcpy(p, ids, (size_t)count * sizeof(*ids)); p += (size_t)count * sizeof(*ids);
    if (dense_count) memcpy(p, dense, (size_t)dense_count * sizeof(*dense));
    e->key_bytes = key_bytes; e->input_bytes = input_bytes; e->plan_bytes = plan_bytes;
    e->ids_offset = ids_offset;
    e->count = count; e->dense_count = dense_count; e->prepared = prepared;
    c->next = (c->next + 1u) % RSX_RAW_PLAN_CACHE_SLOTS;
    return 1;
}
#endif
