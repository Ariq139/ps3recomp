#ifndef XRD_NATIVE_JOB_PLAN_H
#define XRD_NATIVE_JOB_PLAN_H
#include "spu_native_job_registry.h"
#include "spu_native_xrd_a96_job28.h"

/* Strict offline adapter for the three recovered image formats. This does
 * not authorize direct production memory accesses. A production caller must
 * separately establish immutable job/descriptor lifetime, committed ordinary
 * memory, DMA ownership, reservation invalidation, hooks and completion. */
typedef int (*xrd_range_fn)(void *user,uint32_t ea,uint32_t bytes,int writing);
typedef struct xrd_native_plan {
    uint32_t src,dst,count,worker_slot,get_tag,put_tag,stride;
    uint32_t matrix[16],palette[256*16];
    int weighted;
} xrd_native_plan;
static inline uint16_t xrd_be16(const uint8_t *p)
{ return (uint16_t)(((unsigned)p[0]<<8)|p[1]); }
static inline int xrd_zero_except(const uint8_t *p,unsigned bytes,
    const uint8_t *allowed)
{
    for(unsigned i=0;i<bytes;++i)if(p[i]&&!allowed[i])return 0;
    return 1;
}
static inline int xrd_span(uint32_t ea,uint64_t bytes)
{ return ea>=0x10000u && !(ea&15u) && bytes && bytes<=UINT32_MAX &&
         (uint64_t)ea+bytes<=UINT64_C(0x100000000); }

/* Zero means decline, never call execute. Stage reads are the original cache
 * then IO snapshots, not workload-channel transfers. The range predicate
 * must be side-effect-free; it must not commit guest pages. The read callback
 * must not publish writes or other guest-visible side effects. The caller
 * owns the returned plan until synchronous execute returns. */
static inline int xrd_native_prepare(xrd_native_plan *out,
    const spu_native_job_invocation *job,unsigned worker_slot,
    xrd_range_fn range,xrd6_read_fn stage_read,void *user)
{
    if(!out||!job||!job->image||!job->descriptor||!xrd_span(job->job_ea,256)||
       job->descriptor_size!=256||worker_slot>3||!range||!stage_read)return 0;
    const int weighted=job->fingerprint==UINT64_C(0xA96F7BFCEB376D57)&&job->image_size==29408;
    const int rigid24=job->fingerprint==UINT64_C(0x6E7DE3E6FC4F280F)&&job->image_size==26592;
    const int rigid28=job->fingerprint==UINT64_C(0x3459B0866D6A73E2)&&job->image_size==26592;
    if(!weighted&&!rigid24&&!rigid28)return 0;
    const uint8_t *d=job->descriptor;
    /* Restrict to the explicitly replayed header geometry, one input list
     * entry, one/two cache entries and no descriptor user-data extensions. */
    if(xrd6_be_word(d)||!xrd_span(xrd6_be_word(d+4)&~1u,job->image_size)||
       xrd_be16(d+8)*16u!=job->image_size||xrd_be16(d+10)!=8||
       xrd6_be_word(d+0x14)!=256||xrd6_be_word(d+0x18)!=24576||
       xrd_be16(d+0x1c)!=512||xrd_be16(d+0x1e)!=2048||
       xrd6_be_word(d+0x24)!=(weighted?16u:8u)||
       xrd6_be_word(d+0x30)!=256||xrd6_be_word(d+0x38)!=64||
       (weighted&&xrd6_be_word(d+0x40)!=16384))return 0;
    /* Fixed header fields above plus the 3 entry EAs are the only nonzero
     * bytes in the observed fixture. Future descriptor shapes need evidence. */
    uint8_t allowed[256]={0};
    memset(allowed+4,1,8); memset(allowed+0x14,1,12);
    memset(allowed+0x24,1,4); memset(allowed+0x30,1,weighted?24:16);
    if(!xrd_zero_except(d,256,allowed))return 0;
    uint32_t param_ea=xrd6_be_word(d+0x34),cache_ea=xrd6_be_word(d+0x3c);
    uint32_t pal_ea=weighted?xrd6_be_word(d+0x44):0;
    if(!xrd_span(param_ea,256)||!xrd_span(cache_ea,64)||
       (weighted&&!xrd_span(pal_ea,16384))||!range(user,cache_ea,64,0)||
       (weighted&&!range(user,pal_ea,16384,0))||!range(user,param_ea,256,0))return 0;
    uint8_t params[256],cache[64];
    /* Preserve manager staging order. Even the unused first cache is read
     * to model the original ordinary-memory read footprint. */
    if(stage_read(user,cache_ea,cache,64)||
       (weighted&&stage_read(user,pal_ea,out->palette,16384))||
       stage_read(user,param_ea,params,256))return 0;
    uint32_t stride=rigid24?24u:28u,format=(stride<<16)|stride;
    if(xrd6_be_word(params+0x60)!=format||xrd6_be_word(params+0x64)!=format)return 0;
    memset(allowed,0,sizeof allowed);
    memset(allowed,1,0x48); memset(allowed+0x5c,1,12);
    if(!xrd_zero_except(params,256,allowed))return 0;
    out->src=xrd6_be_word(params+0x40);out->dst=xrd6_be_word(params+0x44);
    out->count=xrd6_be_word(params+0x5c);out->worker_slot=worker_slot;
    if(!out->count||out->count>XRD6_MAX_REPLAY_VERTICES)return 0;
    uint32_t chunk=weighted?XRDA_CHUNK_VERTICES:rigid28?XRD3459_CHUNK_VERTICES:XRD6_CHUNK_VERTICES;
    uint64_t bytes=(uint64_t)out->count*stride;
    uint64_t reads=out->count<chunk?(bytes+15u)&~UINT64_C(15):
        (uint64_t)(out->count/chunk+1)*chunk*stride;
    if(!xrd_span(out->src,reads)||!xrd_span(out->dst,bytes)||
       (out->src!=out->dst&&(uint64_t)out->src+reads>out->dst&&
        (uint64_t)out->dst+bytes>out->src)||
       !range(user,out->src,(uint32_t)reads,0)||!range(user,out->dst,(uint32_t)bytes,1))return 0;
    for(unsigned i=0;i<16;++i)out->matrix[i]=xrd6_be_word(params+4*i);
    if(weighted)for(unsigned i=0;i<256*16;++i)
        out->palette[i]=xrd6_be_word((const uint8_t*)&out->palette[i]);
    static const uint32_t tags[4]={3,12,21,0};
    out->get_tag=tags[worker_slot];out->put_tag=worker_slot;out->weighted=weighted;out->stride=stride;
    return 1;
}
/* Only call after successful prepare and identity verification. No fallback
 * after execute: callbacks may already have published writes. */
static inline int xrd_native_execute(const xrd_native_plan *p,
    xrd6_read_fn read,xrd6_write_fn write,void *user)
{
    if(!p)return -1;
    return p->weighted?xrdA_job28(p->src,p->dst,p->count,p->palette,256,read,write,user):
                       xrd6_job(p->src,p->dst,p->count,p->stride,p->matrix,read,write,user);
}
#endif
