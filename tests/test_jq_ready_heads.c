#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#define CELL_SPURS_JQ_MAX_QUEUES 32
#define TASKS 256u
typedef struct JqTask {
    unsigned queue_slot,barrier;
    uint64_t sequence;
    struct JqTask* next;
} JqTask;
static JqTask tasks[TASKS], reference[TASKS];
/* 0 not admitted, 1 pending, 2 executing, 3 complete. */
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
static uint32_t rng=123;
static uint32_t random_word(void){rng=rng*1664525u+1013904223u;return rng;}
int main(void)
{
    unsigned long long dispatches=0;
    for(unsigned trial=0;trial<256;++trial) {
        JqDispatchHeads ready={0},scan={0};
        for(unsigned i=0;i<TASKS;++i) {
            tasks[i]=(JqTask){(random_word()>>16)&31u,(random_word()>>24)%5u==0,i,NULL};
            reference[i]=tasks[i];state[i]=0;
        }
        unsigned admitted=0,done=0;
        for(unsigned step=0;done<TASKS && step<TASKS*20u;++step) {
            unsigned action=random_word()%3u;
            if(admitted<TASKS && (action==0 || step==0)) {
                unsigned i=admitted++;
                state[i]=1;
                jq_heads_enqueue(&ready,&tasks[i]);
                jq_heads_enqueue(&scan,&reference[i]);
                jq_heads_refresh(&ready,tasks[i].queue_slot);
            }
            if(action==1 || admitted==TASKS) {
                JqTask* a=jq_heads_take_ready(&ready);
                JqTask* b=jq_heads_take(&scan);
                check((a!=NULL)==(b!=NULL));
                if(a) {
                    check(a->sequence==b->sequence && state[a->sequence]==1);
                    state[a->sequence]=2;++dispatches;
                    jq_heads_refresh(&ready,a->queue_slot);
                }
            }
            if(action==2 || admitted==TASKS) {
                unsigned start=random_word()%TASKS;
                for(unsigned k=0;k<TASKS;++k) {
                    unsigned i=(start+k)%TASKS;
                    if(state[i]!=2)continue;
                    state[i]=3;++done;
                    jq_heads_refresh(&ready,tasks[i].queue_slot);break;
                }
            }
            uint32_t expected=0;
            for(unsigned q=0;q<32;++q)
                if(ready.head[q] && jq_task_runnable(ready.head[q]))expected|=1u<<q;
            check(ready.ready==expected);
        }
        check(done==TASKS && !ready.active && !ready.ready && !scan.active);
    }
    printf("PASS: %llu ready-head dispatches match ordered scan, including barriers\n",dispatches);
    return 0;
}
