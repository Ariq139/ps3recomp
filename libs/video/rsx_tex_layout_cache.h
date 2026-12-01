#ifndef PS3RECOMP_RSX_TEX_LAYOUT_CACHE_H
#define PS3RECOMP_RSX_TEX_LAYOUT_CACHE_H
#include <stdint.h>
#include <string.h>
/* Include after rsx_texture_layout.h. Geometry only; no guest bytes or
 * addresses. The caller still validates every mip span before use. */
#define RSX_TEX_LAYOUT_CACHE_SLOTS 64u
typedef struct {
    uint32_t fmt, w, h, pitch, mips, chain;
} rsx_tex_layout_key;
typedef struct {
    rsx_tex_layout_key key;
    rsx_tex_level levels[RSX_MAX_TEXTURE_LEVELS];
    uint32_t count;
} rsx_tex_layout_entry;
typedef struct {
    rsx_tex_layout_entry entries[RSX_TEX_LAYOUT_CACHE_SLOTS];
    uint64_t hits, misses;
} rsx_tex_layout_cache;

static inline unsigned rsx_tex_layout_bucket(rsx_tex_layout_key k)
{
    uint32_t h = k.fmt;
    h = h * 16777619u ^ k.w;
    h = h * 16777619u ^ k.h;
    h = h * 16777619u ^ k.pitch;
    h = h * 16777619u ^ k.mips;
    h = h * 16777619u ^ k.chain;
    h ^= h >> 16;
    h *= 0x7feb352du;
    return (h ^ (h >> 15)) & (RSX_TEX_LAYOUT_CACHE_SLOTS - 1u);
}

static inline uint32_t rsx_tex_layout_compute(rsx_tex_layout_key k, rsx_tex_level* out)
{
    if (k.chain) return rsx_texture_mip_chain(k.fmt, k.w, k.h, k.mips, k.pitch, out);
    out[0].w = k.w; out[0].h = k.h; out[0].offset = 0;
    rsx_texture_layout_pitched(k.fmt, k.w, k.h, k.pitch, &out[0].tl);
    return 1;
}

static inline const rsx_tex_level* rsx_tex_layout_get(rsx_tex_layout_cache* cache,
    rsx_tex_layout_key k, rsx_tex_level* scratch, uint32_t* count, int enabled)
{
    if (!enabled) {
        *count = rsx_tex_layout_compute(k, scratch);
        return scratch;
    }
    rsx_tex_layout_entry* e = &cache->entries[rsx_tex_layout_bucket(k)];
    if (e->count && !memcmp(&e->key, &k, sizeof(k))) {
        ++cache->hits;
    } else {
        ++cache->misses;
        e->count = rsx_tex_layout_compute(k, e->levels);
        e->key = k;
    }
    *count = e->count;
    return e->levels;
}
#endif
