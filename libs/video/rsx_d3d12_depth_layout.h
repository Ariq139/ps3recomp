#ifndef PS3RECOMP_RSX_D3D12_DEPTH_LAYOUT_H
#define PS3RECOMP_RSX_D3D12_DEPTH_LAYOUT_H

#include <stdint.h>

typedef struct {
    uint32_t ea, pitch, format;
} rsx_depth_key;

typedef struct {
    rsx_depth_key key;
    uint32_t w, h;
    int slot;
    int created;
} rsx_depth_group;

static inline int rsx_depth_key_equal(rsx_depth_key a, rsx_depth_key b, int strict)
{
    return a.ea == b.ea && (!strict || (a.pitch == b.pitch && a.format == b.format));
}

static inline uint32_t rsx_depth_key_hash(rsx_depth_key key, int strict)
{
    uint32_t hash = key.ea * UINT32_C(2654435761);
    if (strict) {
        hash ^= (key.pitch >> 2) * UINT32_C(2246822519);
        hash ^= key.format * UINT32_C(3266489917);
        hash ^= hash >> 16;
    }
    return hash;
}

/* Table entries are group index + 1. Legacy mode intentionally keeps the
 * first format and largest pitch; strict mode groups by the full layout. */
static inline uint32_t rsx_depth_group_add(rsx_depth_group* groups,
    uint32_t capacity, uint32_t* count, uint32_t* table, uint32_t table_size,
    rsx_depth_key key, uint32_t w, uint32_t h, int strict)
{
    if (!key.ea || key.ea == UINT32_MAX || !table_size ||
        (table_size & (table_size - 1u))) return UINT32_MAX;
    uint32_t hash = rsx_depth_key_hash(key, strict) & (table_size - 1u);
    for (uint32_t probe = 0; probe < table_size; ++probe) {
        if (!table[hash]) {
            if (*count >= capacity) return UINT32_MAX;
            const uint32_t i = (*count)++;
            table[hash] = i + 1u;
            groups[i] = (rsx_depth_group){key, w, h, -1, 0};
            return i;
        }
        const uint32_t i = table[hash] - 1u;
        rsx_depth_group* g = &groups[i];
        if (rsx_depth_key_equal(g->key, key, strict)) {
            if (w > g->w) g->w = w;
            if (h > g->h) g->h = h;
            if (key.pitch > g->key.pitch) g->key.pitch = key.pitch;
            return i;
        }
        hash = (hash + 1u) & (table_size - 1u);
    }
    return UINT32_MAX;
}

/* Texture aliases refer to the newest depth write, not whichever layout was
 * allocated last. Stable tie-breaking preserves first-slot selection. */
static inline int rsx_depth_newer(int selected, uint64_t serial, uint64_t candidate)
{
    return selected < 0 || candidate > serial;
}

/* RSX and D3D12 have separate depth/stencil clear bits. Z16 has no stencil. */
static inline uint32_t rsx_depth_clear_mask(uint32_t mask, uint32_t format)
{
    return mask & (format == 1u ? 1u : 3u);
}

#endif
