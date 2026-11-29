#ifndef PS3RECOMP_SPU_JOB_RESET_PLAN_H
#define PS3RECOMP_SPU_JOB_RESET_PLAN_H
#include <stdint.h>
#include <string.h>

/* Only the JQ immutable 128/256-byte descriptor path is eligible. Every
 * range must be unconditionally overwritten by the existing staging loops
 * before execution. Reject overlap, overflow, truncated lists and small
 * savings; leave all padding, stack, scratch and context bytes initialized. */
#define SPU_JOB_RESET_LS 0x40000u
#define SPU_JOB_RESET_LIMIT (SPU_JOB_RESET_LS - 0x440u)
#define SPU_JOB_RESET_RANGES 27u
#define SPU_JOB_RESET_MIN_SAVED 16384u
typedef struct { uint32_t begin, end; } spu_job_reset_range;
typedef struct {
    unsigned count;
    uint32_t saved;
    spu_job_reset_range ranges[SPU_JOB_RESET_RANGES];
} spu_job_reset_plan;

static inline uint64_t spu_job_reset_align(uint64_t n, uint64_t align)
{
    return (n + align - 1) & ~(align - 1);
}
static inline uint32_t spu_job_reset_be32(const uint8_t* p)
{
    return ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
}
static inline int spu_job_reset_append(spu_job_reset_plan* plan, uint64_t begin, uint64_t size)
{
    if (!size || begin + size > SPU_JOB_RESET_LIMIT) return 0;
    if (plan->count) {
        spu_job_reset_range* last = &plan->ranges[plan->count-1];
        if (begin < last->end) return 0;
        if (begin == last->end) {
            last->end = (uint32_t)(begin + size);
            plan->saved += (uint32_t)size;
            return 1;
        }
    }
    if (plan->count == SPU_JOB_RESET_RANGES) return 0;
    plan->ranges[plan->count++] = (spu_job_reset_range){(uint32_t)begin, (uint32_t)(begin+size)};
    plan->saved += (uint32_t)size;
    return 1;
}
static inline int spu_job_reset_make(spu_job_reset_plan* plan,
    const uint8_t* desc, uint32_t desc_size, uint32_t binary,
    uint32_t io, uint32_t out, uint32_t stack, uint32_t scratch,
    uint32_t dma_count, uint32_t cache_count)
{
    plan->count = plan->saved = 0;
    if (!desc || (desc_size != 128 && desc_size != 256) || cache_count > 4 ||
        (uint64_t)dma_count + cache_count > (desc_size - 48u)/8u ||
        !spu_job_reset_append(plan, 0, binary)) return 0;
    uint64_t io_start = spu_job_reset_align(binary, 1024);
    uint64_t io_end = io_start + spu_job_reset_align(io, 1024);
    uint64_t cache_start = io_end + spu_job_reset_align(out, 1024) +
        spu_job_reset_align((uint64_t)stack + scratch, 1024);
    if (cache_start > SPU_JOB_RESET_LIMIT) return 0;
    uint64_t pos = io_start;
    for (uint32_t i = 0; i < dma_count + cache_count; ++i) {
        int cache = i >= dma_count;
        if (i == dma_count) pos = cache_start;
        const uint8_t* entry = desc + 48u + 8u*i;
        uint32_t size = spu_job_reset_be32(entry), ea = spu_job_reset_be32(entry+4);
        if (!cache) size &= 0x7FFFu;
        if (!size || !ea) continue;
        uint64_t next = pos + spu_job_reset_align(size, cache ? 1024 : 16);
        if ((uint64_t)ea + size > 0x100000000ull ||
            next > (cache ? SPU_JOB_RESET_LIMIT : io_end) ||
            !spu_job_reset_append(plan, pos, size)) return 0;
        pos = next;
    }
    return plan->saved - binary >= SPU_JOB_RESET_MIN_SAVED;
}
static inline void spu_job_reset_clear(uint8_t* ls, const spu_job_reset_plan* plan)
{
    uint32_t pos = 0;
    for (unsigned i = 0; i < plan->count; ++i) {
        const spu_job_reset_range* r = &plan->ranges[i];
        memset(ls + pos, 0, r->begin - pos);
        pos = r->end;
    }
    memset(ls + pos, 0, SPU_JOB_RESET_LS - pos);
}
#endif
