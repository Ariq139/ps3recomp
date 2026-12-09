/* Pool-lock-owned preference hints, not guest dependencies. Include after
 * jq_dependency_prefix.h. Invalidate on queued-list mutation or any waiter
 * registration, unlink or generation advance. Limit is immutable at launch.
 * Runnable-head validation and oldest-dispatch fairness remain separate. */
#ifndef PS3RECOMP_JQ_PREFIX_CACHE_H
#define PS3RECOMP_JQ_PREFIX_CACHE_H
#include <stdint.h>
typedef struct { uint32_t valid, matching; } JqPrefixCache;
static inline void jq_prefix_cache_invalidate(JqPrefixCache* c,unsigned slot)
{
    c->valid &= ~(UINT32_C(1)<<slot);
}
static inline int jq_prefix_scan(const JqTask* head,const JqCompletionWaiter* w,
                                 uint64_t generation,unsigned limit)
{
    for(;w;w=w->next)
        if(w->generation==generation&&jq_prefix_matches_waiter(head,w,limit))return 1;
    return 0;
}
static inline int jq_prefix_cache_match(JqPrefixCache* c,unsigned slot,
    const JqTask* head,const JqCompletionWaiter* w,uint64_t generation,unsigned limit)
{
    const uint32_t bit=UINT32_C(1)<<slot;
    if(!(c->valid&bit)){
        if(jq_prefix_scan(head,w,generation,limit))c->matching|=bit;
        else c->matching&=~bit;
        c->valid|=bit;
    }
    return (c->matching&bit)!=0;
}
/* Never gate shutdown or a mode without the authoritative ready index. */
static inline int jq_ready_wake_needed(int filter,int indexed,uint32_t ready,int stopping)
{
    return stopping||!filter||!indexed||ready!=0;
}
#endif
