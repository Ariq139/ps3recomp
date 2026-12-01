#ifndef PS3RECOMP_SPU_OVERLAY_LOOKUP_CACHE_H
#define PS3RECOMP_SPU_OVERLAY_LOOKUP_CACHE_H
#include <stdint.h>

/* Included after spu_fn and spu_reg_entry. This caches only the pure
 * registry result of the existing musttail overlay-first/base lookup,
 * not residency verification or the full indirect-branch resolver. */
#define SPU_OVERLAY_CACHE_SLOTS 256u
typedef struct {
    spu_fn fn;
    uint32_t epoch, addr;
    int overlay, base;
} spu_overlay_lookup_entry;
typedef const spu_reg_entry* (*spu_overlay_lookup_fn)(uint32_t, int);
typedef void (*spu_overlay_report_fn)(uint32_t, int, int);

static inline unsigned spu_overlay_cache_index(uint32_t addr, int overlay, int base)
{
    uint32_t h = (addr >> 2) ^ ((uint32_t)overlay * 0x9e3779b1u) ^
        ((uint32_t)base * 0x85ebca6bu);
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    return h & (SPU_OVERLAY_CACHE_SLOTS - 1u);
}

/* Exact first-match semantics: even a registered NULL fn can trigger a
 * cross-image diagnostic before the original fallback to the base image. */
static inline spu_fn spu_overlay_resolve_entry(const spu_reg_entry* match,
    uint32_t addr, int image, spu_overlay_report_fn report, int* diagnostic)
{
    if (!match) return 0;
    if (match->image_id != image) {
        *diagnostic = 1;
        report(addr, image, match->image_id);
    }
    return match->fn;
}

/* epoch = registry count + 1; read BEFORE either lookup. Append-only
 * registration invalidates even a cached miss. Never admit a lookup that
 * produces a cross-image diagnostic, including an overlay NULL followed
 * by a valid base result. That path must keep reporting exactly as before. */
static inline spu_fn spu_overlay_lookup_cached(spu_overlay_lookup_entry* entries,
    uint32_t epoch, uint32_t addr, int overlay, int base,
    spu_overlay_lookup_fn lookup, spu_overlay_report_fn report)
{
    spu_overlay_lookup_entry* e = &entries[spu_overlay_cache_index(addr, overlay, base)];
    if (e->epoch == epoch && e->addr == addr && e->overlay == overlay && e->base == base)
        return e->fn;
    int diagnostic = 0;
    spu_fn fn = overlay ? spu_overlay_resolve_entry(lookup(addr, overlay), addr,
        overlay, report, &diagnostic) : 0;
    if (!fn) fn = spu_overlay_resolve_entry(lookup(addr, base), addr, base,
        report, &diagnostic);
    if (!diagnostic) {
        e->fn = fn; e->addr = addr; e->overlay = overlay; e->base = base; e->epoch = epoch;
    }
    return fn;
}
#endif
