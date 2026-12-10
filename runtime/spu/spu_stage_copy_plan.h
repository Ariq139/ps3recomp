#ifndef PS3RECOMP_SPU_STAGE_COPY_PLAN_H
#define PS3RECOMP_SPU_STAGE_COPY_PLAN_H
#include <stdint.h>
#include <string.h>

/* Immutable descriptor only. Collect the exact existing cache-then-input
 * order. Merge only adjacent guest and LS byte ranges, never alignment gaps. */
#define SPU_STAGE_LS 0x40000u
#define SPU_STAGE_MAX 26u
typedef struct { uint32_t ea, ls, size; } spu_stage_copy;
typedef struct {
    spu_stage_copy runs[SPU_STAGE_MAX];
    uint32_t n, copies, cache_ls[4], cache_end, io_end;
} spu_stage_plan;
static inline uint32_t spu_stage_be32(const uint8_t* p)
{
    return ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
}
/* A complete immutable list can be read without two snapshot bounds
 * checks per entry. A wrapped or truncated descriptor retains the original
 * job_g64 path, including its live-guest fallback for missing bytes. */
static inline const uint8_t* spu_stage_snapshot_list(const uint8_t* desc,
    uint32_t ea, uint32_t size, uint32_t dma, uint32_t ncache)
{
    if (!desc || (size != 128 && size != 256) || ncache > 4 ||
        (uint64_t)dma + ncache > (size-48u)/8u ||
        (uint64_t)ea + size > 0x100000000ull) return NULL;
    return desc+48u;
}
static inline uint64_t spu_stage_snapshot_entry(const uint8_t* p)
{
    return ((uint64_t)spu_stage_be32(p)<<32) | spu_stage_be32(p+4);
}
static inline int spu_stage_add(spu_stage_plan* p, uint32_t ea, uint32_t ls, uint32_t size)
{
    if (!size || (uint64_t)ea + size > 0x100000000ull || (uint64_t)ls + size > SPU_STAGE_LS) return 0;
    ++p->copies;
    if (p->n) {
        spu_stage_copy* prev = &p->runs[p->n-1];
        if ((uint64_t)prev->ea + prev->size == ea && prev->ls + prev->size == ls) {
            prev->size += size;
            return 1;
        }
    }
    if (p->n == SPU_STAGE_MAX) return 0;
    p->runs[p->n++] = (spu_stage_copy){ea, ls, size};
    return 1;
}
/* Valid unmerged lists can be executed too, but the historical API
 * reports only plans that actually merge copies. */
enum spu_stage_result { SPU_STAGE_INVALID, SPU_STAGE_VALID, SPU_STAGE_MERGED };
static inline int spu_stage_make_checked(spu_stage_plan* p, const uint8_t* desc,
    uint32_t desc_size, uint32_t n_dma, uint32_t n_cache, uint32_t io, uint32_t cache)
{
    memset(p, 0, sizeof(*p));
    if (!desc || (desc_size != 128 && desc_size != 256) || n_cache > 4 ||
        (uint64_t)n_dma + n_cache > (desc_size-48u)/8u || !io || io > cache || cache > SPU_STAGE_LS) return 0;
    uint32_t pos = cache;
    for (uint32_t i = 0; i < n_cache; ++i) {
        const uint8_t* e = desc + 48u + 8u*(n_dma+i);
        uint32_t size = spu_stage_be32(e), ea = spu_stage_be32(e+4);
        if (!size || !ea) continue;
        if (!spu_stage_add(p, ea, pos, size)) return 0;
        p->cache_ls[i] = pos;
        pos += (size + 1023u) & ~1023u;
        if (pos > SPU_STAGE_LS) return 0;
    }
    p->cache_end = pos;
    pos = io;
    for (uint32_t i = 0; i < n_dma; ++i) {
        const uint8_t* e = desc + 48u + 8u*i;
        uint32_t size = spu_stage_be32(e) & 0x7FFFu, ea = spu_stage_be32(e+4);
        if (!size || !ea) continue;
        if (!spu_stage_add(p, ea, pos, size)) return 0;
        pos += (size + 15u) & ~15u;
        if (pos > cache) return 0;
    }
    p->io_end = pos;
    return p->n < p->copies ? SPU_STAGE_MERGED : SPU_STAGE_VALID;
}
static inline int spu_stage_make(spu_stage_plan* p, const uint8_t* desc,
    uint32_t desc_size, uint32_t n_dma, uint32_t n_cache, uint32_t io, uint32_t cache)
{
    return spu_stage_make_checked(p,desc,desc_size,n_dma,n_cache,io,cache)==SPU_STAGE_MERGED;
}
static inline void spu_stage_execute(const spu_stage_plan* p, uint8_t* ls, const uint8_t* guest)
{
    for (uint32_t i = 0; i < p->n; ++i) {
        const spu_stage_copy* r = &p->runs[i];
        memcpy(ls + r->ls, guest + r->ea, r->size);
    }
}
#endif
