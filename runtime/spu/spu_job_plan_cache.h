#ifndef PS3RECOMP_SPU_JOB_PLAN_CACHE_H
#define PS3RECOMP_SPU_JOB_PLAN_CACHE_H
#include "spu_job_reset_plan.h"
#include "spu_stage_copy_plan.h"

/* Worker-private, bounded cache of pure planning results. Compare only
 * descriptor inputs read by each planner and every scalar input. Never
 * cache guest payloads or host/LS pointers. Immutable descriptors only. */
#define SPU_JOB_PLAN_SLOTS 4u
typedef struct {
    uint32_t size, args[8];
    uint8_t descriptor[256];
} spu_job_plan_key;
typedef struct {
    spu_job_plan_key key;
    spu_job_reset_plan plan;
    int result;
} spu_job_reset_cached_entry;
typedef struct {
    spu_job_plan_key key;
    spu_stage_plan plan;
    int result;
} spu_stage_cached_entry;
typedef struct {
    spu_job_reset_cached_entry reset[SPU_JOB_PLAN_SLOTS];
    spu_stage_cached_entry stage[SPU_JOB_PLAN_SLOTS];
    unsigned reset_next, stage_next, stage_recent;
} spu_job_plan_cache;

static inline int spu_job_plan_match(const spu_job_plan_key* k,
    const uint8_t* desc, uint32_t size, const uint32_t args[8])
{
    return k->size == size && !memcmp(k->args, args, sizeof(k->args)) &&
        !memcmp(k->descriptor, desc, size);
}
/* All invalid descriptor shapes retain the exact original key. For valid
 * shapes reset geometry depends on size, whether an entry is skipped,
 * and EA+size wrap, not the actual nonzero guest source address. */
static inline int spu_job_plan_list_valid(uint32_t size,uint32_t dma,uint32_t nc)
{
    return (size==128u || size==256u) && nc<=4u &&
        (uint64_t)dma+nc<=(size-48u)/8u;
}
static inline int spu_job_plan_reset_match(const spu_job_plan_key* k,
    const uint8_t* desc,uint32_t size,const uint32_t args[8])
{
    if(k->size!=size || memcmp(k->args,args,sizeof(k->args)))return 0;
    const uint32_t dma=args[5],nc=args[6];
    if(!spu_job_plan_list_valid(size,dma,nc))
        return spu_job_plan_match(k,desc,size,args);
    for(uint32_t i=0;i<dma+nc;++i) {
        const uint8_t* a=k->descriptor+48u+8u*i;
        const uint8_t* b=desc+48u+8u*i;
        const uint32_t mask=i<dma?0x7fffu:UINT32_MAX;
        const uint32_t as=spu_job_reset_be32(a)&mask,bs=spu_job_reset_be32(b)&mask;
        const uint32_t ae=spu_job_reset_be32(a+4),be=spu_job_reset_be32(b+4);
        if((!as || !ae) && (!bs || !be))continue;
        if(as!=bs || !ae || !be ||
           (((uint64_t)ae+as>0x100000000ull)!=((uint64_t)be+bs>0x100000000ull)))return 0;
    }
    return 1;
}
static inline int spu_job_plan_stage_match(const spu_job_plan_key* k,
    const uint8_t* desc,uint32_t size,const uint32_t args[8])
{
    if(k->size!=size || memcmp(k->args,args,sizeof(k->args)))return 0;
    if(!spu_job_plan_list_valid(size,args[0],args[1]))
        return spu_job_plan_match(k,desc,size,args);
    return !memcmp(k->descriptor+48u,desc+48u,8u*(args[0]+args[1]));
}
static inline void spu_job_plan_key_set(spu_job_plan_key* k,
    const uint8_t* desc, uint32_t size, const uint32_t args[8])
{
    k->size = size;
    memcpy(k->args, args, sizeof(k->args));
    memcpy(k->descriptor, desc, size);
}
static inline int spu_job_reset_cached(spu_job_plan_cache* cache,
    spu_job_reset_plan* plan, const uint8_t* desc, uint32_t size,
    uint32_t binary, uint32_t io, uint32_t out, uint32_t stack,
    uint32_t scratch, uint32_t dma, uint32_t ncache)
{
    if (!cache || !desc || (size != 128 && size != 256))
        return spu_job_reset_make(plan,desc,size,binary,io,out,stack,scratch,dma,ncache);
    const uint32_t args[8] = {binary,io,out,stack,scratch,dma,ncache,0};
    for (unsigned i=0; i<SPU_JOB_PLAN_SLOTS; ++i) {
        const spu_job_reset_cached_entry* e=&cache->reset[i];
        if (spu_job_plan_reset_match(&e->key,desc,size,args)) {
            *plan=e->plan;
            return e->result;
        }
    }
    memset(plan,0,sizeof(*plan));
    const int ok=spu_job_reset_make(plan,desc,size,binary,io,out,stack,scratch,dma,ncache);
    spu_job_reset_cached_entry* e=&cache->reset[cache->reset_next++ % SPU_JOB_PLAN_SLOTS];
    spu_job_plan_key_set(&e->key,desc,size,args);
    e->plan=*plan; e->result=ok;
    return ok;
}
/* Cache successful unmerged plans as well as merged and rejected lists.
 * Only immutable descriptors with exact list bytes and scalar inputs
 * participate. MRU is a search hint, never a replacement for comparison. */
static inline const spu_stage_cached_entry* spu_stage_cache_entry(spu_job_plan_cache* cache,
    const uint8_t* desc, uint32_t size, uint32_t dma, uint32_t ncache,
    uint32_t io, uint32_t start)
{
    const uint32_t args[8] = {dma,ncache,io,start,0,0,0,0};
    for (unsigned j=0; j<SPU_JOB_PLAN_SLOTS; ++j) {
        const unsigned i=(cache->stage_recent+j)%SPU_JOB_PLAN_SLOTS;
        const spu_stage_cached_entry* e=&cache->stage[i];
        if (spu_job_plan_stage_match(&e->key,desc,size,args)) {
            cache->stage_recent=i;
            return e;
        }
    }
    const unsigned i=cache->stage_next++ % SPU_JOB_PLAN_SLOTS;
    spu_stage_cached_entry* e=&cache->stage[i];
    spu_job_plan_key_set(&e->key,desc,size,args);
    e->result=spu_stage_make_checked(&e->plan,desc,size,dma,ncache,io,start);
    cache->stage_recent=i;
    return e;
}
static inline int spu_stage_cached(spu_job_plan_cache* cache, spu_stage_plan* plan,
    const uint8_t* desc, uint32_t size, uint32_t dma, uint32_t ncache,
    uint32_t io, uint32_t start)
{
    if (!cache || !desc || (size != 128 && size != 256))
        return spu_stage_make(plan,desc,size,dma,ncache,io,start);
    const spu_stage_cached_entry* e=spu_stage_cache_entry(cache,desc,size,dma,ncache,io,start);
    *plan=e->plan;
    return e->result==SPU_STAGE_MERGED;
}
/* Borrow a worker-private plan until the next stage-cache operation.
 * No guest payload or LS/guest pointer is cached. Consume immediately
 * before entering the job, never retain across execution or callbacks. */
static inline const spu_stage_plan* spu_stage_cached_view(spu_job_plan_cache* cache,
    const uint8_t* desc, uint32_t size, uint32_t dma, uint32_t ncache,
    uint32_t io, uint32_t start)
{
    if (!cache || !desc || (size != 128 && size != 256)) return NULL;
    const spu_stage_cached_entry* e=spu_stage_cache_entry(cache,desc,size,dma,ncache,io,start);
    return e->result==SPU_STAGE_INVALID ? NULL : &e->plan;
}
#endif
