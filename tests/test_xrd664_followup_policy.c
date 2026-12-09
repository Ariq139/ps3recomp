/* Portable tests of the exact production policy headers (not JQ or D3D12
 * integration). clang -std=c17 -O2 -Wall -Wextra -Werror \
 * -fsanitize=address,undefined tests/test_xrd664_followup_policy.c -o /tmp/test_policy
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct JqTask {
    struct JqTask* next;
    uint32_t id,tag;
    uint64_t tag_serial;
} JqTask;
typedef struct JqCompletionWaiter {
    struct JqCompletionWaiter* next;
    const uint64_t* target;
    uint64_t generation;
    uint32_t mask,id;
} JqCompletionWaiter;
#include "../libs/spurs/jq_dependency_prefix.h"
#include "../libs/spurs/jq_prefix_cache.h"
#include "../libs/video/rsx_fp_prewarm_backoff.h"

#define SLOTS 32u
#define TASKS 48u
#define WAITERS 8u
#define OPERATIONS 50000u
typedef struct {
    JqTask tasks[TASKS];
    JqCompletionWaiter waiters[WAITERS];
    uint64_t targets[WAITERS][32];
    uint64_t generation,serial;
    unsigned count,waiting;
} Queue;
static Queue queues[SLOTS];
static uint32_t rng=0x9e3779b9u;
static uint32_t random32(void)
{
    rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;
}
static void links(Queue* q)
{
    for(unsigned i=0;i<q->count;i++)q->tasks[i].next=i+1<q->count?&q->tasks[i+1]:NULL;
    for(unsigned i=0;i<q->waiting;i++){
        q->waiters[i].next=i+1<q->waiting?&q->waiters[i+1]:NULL;
        q->waiters[i].target=q->targets[i];
    }
}
static int reference(const Queue* q,unsigned limit)
{
    for(unsigned i=0;i<q->count&&i<limit;i++){
        const JqTask* t=&q->tasks[i];
        for(unsigned j=0;j<q->waiting;j++){
            const JqCompletionWaiter* w=&q->waiters[j];
            if(w->generation!=q->generation)continue;
            if(w->id){if(t->id==w->id)return 1;}
            else if((w->mask&(UINT32_C(1)<<t->tag))&&t->tag_serial<=q->targets[j][t->tag])return 1;
        }
    }
    return 0;
}
static void test_prefix(void)
{
    JqPrefixCache caches[2]={{0},{0}};
    unsigned yes=0,no=0;
    for(unsigned step=0;step<OPERATIONS;step++){
        unsigned slot=random32()%SLOTS;
        Queue* q=&queues[slot];
        switch(random32()%8u){
        case 0:case 1:case 2:
            if(q->count<TASKS){
                JqTask* t=&q->tasks[q->count++];
                t->id=1+random32()%128u;t->tag=random32()%32u;t->tag_serial=++q->serial;
            }
            break;
        case 3:
            if(q->count){--q->count;memmove(q->tasks,q->tasks+1,q->count*sizeof(q->tasks[0]));}
            break;
        case 4:case 5:
            if(q->waiting<WAITERS){
                unsigned w=q->waiting++;
                q->waiters[w].generation=q->generation;
                q->waiters[w].id=random32()%2u?1+random32()%128u:0;
                q->waiters[w].mask=random32();
                for(unsigned j=0;j<32;j++)q->targets[w][j]=q->serial;
            }
            break;
        case 6:
            if(q->waiting){
                unsigned i=random32()%q->waiting;--q->waiting;
                q->waiters[i]=q->waiters[q->waiting];
                memcpy(q->targets[i],q->targets[q->waiting],sizeof(q->targets[i]));
            }
            break;
        case 7:
            ++q->generation;q->count=0; /* old waiters may still need unlinking */
            break;
        }
        links(q);
        for(unsigned k=0;k<2;k++){
            uint32_t old=caches[k].valid;
            jq_prefix_cache_invalidate(&caches[k],slot);
            assert(caches[k].valid==(old&~(UINT32_C(1)<<slot)));
            unsigned limit=k?JQ_DEPENDENCY_PREFIX_LIMIT:1u;
            for(unsigned s=0;s<SLOTS;s++){
                Queue* v=&queues[s];
                int expected=reference(v,limit);
                int actual=jq_prefix_cache_match(&caches[k],s,v->count?v->tasks:NULL,
                    v->waiting?v->waiters:NULL,v->generation,limit);
                assert(actual==expected);
                if(actual)++yes;else ++no;
            }
            assert(caches[k].valid==UINT32_MAX);
        }
    }
    assert(yes&&no);
    printf("PASS: %u prefix-cache comparisons across %u mutations\n",yes+no,OPERATIONS);
}
static void test_wake(void)
{
    for(int filter=0;filter<2;filter++)for(int indexed=0;indexed<2;indexed++)
        for(int stopping=0;stopping<2;stopping++)for(int ready=0;ready<2;ready++){
            int blocked=filter&&indexed&&!stopping&&!ready;
            assert(jq_ready_wake_needed(filter,indexed,ready?UINT32_C(0x80000000):0,stopping)==!blocked);
        }
    puts("PASS: 16 ready-wake policy combinations");
}
static void test_backoff(void)
{
    rsx_fp_prewarm_backoff b={0};
    for(unsigned round=0;round<12;round++){
        assert(!rsx_fp_prewarm_skip(&b));
        rsx_fp_prewarm_observe(&b,0);
        unsigned expected=round<5?1u<<round:RSX_FP_PREWARM_MAX_SKIP;
        assert(b.delay==expected&&b.remaining==expected);
        for(unsigned i=0;i<expected;i++)assert(rsx_fp_prewarm_skip(&b));
        assert(!rsx_fp_prewarm_skip(&b));
    }
    rsx_fp_prewarm_observe(&b,0);assert(rsx_fp_prewarm_skip(&b));
    rsx_fp_prewarm_reset(&b);assert(!rsx_fp_prewarm_skip(&b)&&!b.delay);
    rsx_fp_prewarm_observe(&b,0);assert(b.delay==1);
    rsx_fp_prewarm_observe(&b,3);assert(!rsx_fp_prewarm_skip(&b)&&!b.delay);
    puts("PASS: prewarm backoff cap and immediate demand/productive reset");
}
int main(void){test_prefix();test_wake();test_backoff();return 0;}
