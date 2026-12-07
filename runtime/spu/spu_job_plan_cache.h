#ifndef PS3RECOMP_SPU_JOB_PLAN_CACHE_H
#define PS3RECOMP_SPU_JOB_PLAN_CACHE_H
#include "spu_job_reset_plan.h"
#include "spu_stage_copy_plan.h"

/* Worker-private, bounded cache of pure planning results. Cache descriptor
 * bytes and every scalar input, never guest payloads or host/LS pointers.
 * The caller supplies only immutable descriptor snapshots. */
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
    unsigned reset_next, stage_next;
} spu_job_plan_cache;

static inline int spu_job_plan_match(const spu_job_plan_key* k,
    const uint8_t* desc, uint32_t size, const uint32_t args[8])
{
    return k->size == size && !memcmp(k->args, args, sizeof(k->args)) &&
        !memcmp(k->descriptor, desc, size);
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
        if (spu_job_plan_match(&e->key,desc,size,args)) {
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
static inline int spu_stage_cached(spu_job_plan_cache* cache, spu_stage_plan* plan,
    const uint8_t* desc, uint32_t size, uint32_t dma, uint32_t ncache,
    uint32_t io, uint32_t start)
{
    if (!cache || !desc || (size != 128 && size != 256))
        return spu_stage_make(plan,desc,size,dma,ncache,io,start);
    const uint32_t args[8] = {dma,ncache,io,start,0,0,0,0};
    for (unsigned i=0; i<SPU_JOB_PLAN_SLOTS; ++i) {
        const spu_stage_cached_entry* e=&cache->stage[i];
        if (spu_job_plan_match(&e->key,desc,size,args)) {
            *plan=e->plan;
            return e->result;
        }
    }
    const int ok=spu_stage_make(plan,desc,size,dma,ncache,io,start);
    spu_stage_cached_entry* e=&cache->stage[cache->stage_next++ % SPU_JOB_PLAN_SLOTS];
    spu_job_plan_key_set(&e->key,desc,size,args);
    e->plan=*plan; e->result=ok;
    return ok;
}
#endif
