#ifndef PS3RECOMP_RSX_CONSTANT_GENERATION_CACHE_H
#define PS3RECOMP_RSX_CONSTANT_GENERATION_CACHE_H
#include "rsx_constant_snapshot_cache.h"
#include "rsx_vp_generation.h"

typedef struct {
    const void* owner;
    uint64_t epoch,revision;
    uint64_t hits,audits;
    unsigned checks;
    int failed;
} rsx_constant_generation_cache;

/* The FIFO supplies a self-identity token; copied/external states and
 * diagnostic banks never qualify. The caller owns snapshot-slot lifetime
 * and must invalidate c->valid whenever the upload slot is recycled. */
static inline uint32_t rsx_constant_generation_record(
    rsx_constant_generation_cache* g,rsx_constant_snapshot_cache* c,
    const rsx_vp_generation* gen,const void* owner,const void* trusted_owner,
    const void* bank,unsigned char* scratch,int split,uint32_t slot,void* upload)
{
    const uint32_t n=RSX_CONSTANT_BANK_BYTES;
    const int tracked=split && owner && owner==trusted_owner && gen->epoch && !g->failed;
    int equal=0;
    if(tracked && c->valid && g->owner==owner && g->epoch==gen->epoch &&
       g->revision<=gen->revision &&
       !memcmp(c->bytes+n,scratch+n,RSX_CONSTANT_SNAPSHOT_BYTES-n)) {
        equal=1;
        if(g->revision!=gen->revision)
            for(uint32_t i=0;i<n/RSX_VP_GEN_BLOCK;++i) {
                if(gen->changed[i]<=g->revision)continue;
                const uint32_t off=i*RSX_VP_GEN_BLOCK;
                if(memcmp(c->bytes+off,(const unsigned char*)bank+off,RSX_VP_GEN_BLOCK)) {
                    equal=0;break;
                }
            }
        if(equal && (++g->checks&63u)==0) {
            ++g->audits;
            if(memcmp(c->bytes,bank,n)) { equal=0;g->failed=1; }
        }
    }
    uint32_t result;
    if(equal) { ++g->hits;result=c->slot; }
    else result=split ? rsx_constant_snapshot_record_split(c,bank,scratch,slot,upload)
                      : rsx_constant_snapshot_record(c,scratch,slot,upload);
    g->owner=tracked && !g->failed ? owner : NULL;
    g->epoch=gen->epoch;g->revision=gen->revision;
    return result;
}
#endif
