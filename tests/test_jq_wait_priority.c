#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#define CELL_SPURS_JQ_MAX_QUEUES 32
#define TASKS 128u
typedef struct JqTask {
    unsigned queue_slot,barrier;
    uint64_t sequence;
    struct JqTask* next;
} JqTask;
static JqTask tasks[TASKS];
/* 0 not admitted, 1 queued, 2 executing, 3 complete. */
static unsigned char state[TASKS];
static int jq_task_runnable(const JqTask* t)
{
    for(unsigned i=0;i<t->sequence;++i)
        if((state[i]==1 || state[i]==2) && tasks[i].queue_slot==t->queue_slot &&
           (t->barrier || tasks[i].barrier))return 0;
    return 1;
}
#include "../libs/spurs/jq_dispatch_heads.h"
static void check(int ok){if(!ok)abort();}
static uint32_t rng=0x6432u;
static uint32_t random_word(void){rng=rng*1664525u+1013904223u;return rng;}
static void admit(JqDispatchHeads* h,unsigned i,unsigned q,unsigned barrier)
{
    tasks[i]=(JqTask){q,barrier,i,NULL};state[i]=1;
    jq_heads_enqueue(h,&tasks[i]);jq_heads_refresh(h,q);
}
static JqTask* reference(uint32_t mask)
{
    uint32_t seen=0;
    for(unsigned i=0;i<TASKS;++i) {
        if(state[i]!=1)continue;
        const uint32_t bit=1u<<tasks[i].queue_slot;
        if(seen&bit)continue;
        seen|=bit;
        if((mask&bit) && jq_task_runnable(&tasks[i]))return &tasks[i];
    }
    return NULL;
}
int main(void)
{
    JqDispatchHeads h={0};unsigned credit=1;
    admit(&h,0,0,0);admit(&h,1,1,0);
    check(jq_heads_take_preferred(&h,2u,&credit)==&tasks[1] && !credit);
    state[1]=2;
    check(jq_heads_take_preferred(&h,2u,&credit)==&tasks[0] && credit);
    state[0]=2;
    admit(&h,2,1,0);
    check(jq_heads_take_preferred(&h,2u,&credit)==&tasks[2] && !credit);
    state[2]=2;
    /* An empty poll or a blocked barrier cannot repay the oldest turn. */
    check(!jq_heads_take_preferred(&h,UINT32_MAX,&credit) && !credit);
    admit(&h,3,0,1);
    check(!jq_heads_take_preferred(&h,UINT32_MAX,&credit) && !credit);
    state[0]=3;jq_heads_refresh(&h,0);
    admit(&h,4,1,0);
    check(jq_heads_take_preferred(&h,2u,&credit)==&tasks[3] && credit);
    unsigned long long dispatches=0,preferred=0,empty=0;
    for(unsigned trial=0;trial<512;++trial) {
        h=(JqDispatchHeads){0};credit=1;
        for(unsigned i=0;i<TASKS;++i)state[i]=0;
        unsigned admitted=0,done=0;
        for(unsigned step=0;done<TASKS && step<TASKS*24u;++step) {
            unsigned action=random_word()%3u;
            if(admitted<TASKS && (action==0 || step==0)) {
                unsigned q=(random_word()>>16)&31u;
                unsigned barrier=(random_word()>>24)%5u==0;
                admit(&h,admitted++,q,barrier);
            }
            if(action==1 || admitted==TASKS) {
                uint32_t mask=random_word();
                unsigned expect_credit=credit;
                JqTask* want=credit?reference(mask):NULL;
                if(want){expect_credit=0;++preferred;}
                else {want=reference(UINT32_MAX);if(want)expect_credit=1;}
                JqTask* got=jq_heads_take_preferred(&h,mask,&credit);
                check(got==want && credit==expect_credit);
                if(got) {
                    state[got->sequence]=2;++dispatches;
                    jq_heads_refresh(&h,got->queue_slot);
                } else ++empty;
            }
            if(action==2 || admitted==TASKS) {
                unsigned start=random_word()%TASKS;
                for(unsigned k=0;k<TASKS;++k) {
                    unsigned i=(start+k)%TASKS;
                    if(state[i]!=2)continue;
                    state[i]=3;++done;jq_heads_refresh(&h,tasks[i].queue_slot);break;
                }
            }
            uint32_t expected=0;
            for(unsigned q=0;q<32;++q)
                if(h.head[q] && jq_task_runnable(h.head[q]))expected|=1u<<q;
            check(h.ready==expected);
        }
        check(done==TASKS && !h.active && !h.ready);
    }
    printf("PASS: %llu dispatches, %llu preferred, %llu empty/blocked polls\n",
        dispatches,preferred,empty);
    return 0;
}
