/* Isolated portable policy fixture, not a native runtime integration test.
 * clang -std=c17 -O2 -g -Wall -Wextra -Werror -pthread \
 *   -fsanitize=address,undefined tests/test_xrd664_spu_followup.c -o /tmp/spu-followup
 */
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct JqTask { unsigned serial,kind; } JqTask;
#define JQ_ALLOC_HEADER_CLASS 11u
#include "../libs/spurs/jq_header_mailbox.h"
#include "../runtime/spu/spu_job_cleanup_policy.h"
typedef struct spu_coh_watch {
    struct spu_coh_watch* next;
    uint32_t line;
    void (*wake)(void*);
    void* opaque;
} spu_coh_watch;
#include "../runtime/spu/spu_coh_watch_index.h"

#define N 50000u
static _Atomic(JqTask*) boxes[JQ_MAILBOX_CLASSES];
static atomic_uint received;
static void* producer(void* unused)
{
    (void)unused;
    for(unsigned i=0;i<N;i++){
        JqTask* t=malloc(sizeof(*t));assert(t);
        t->serial=i;t->kind=JQ_ALLOC_HEADER_CLASS;
        while(!jq_mailbox_offer(&boxes[JQ_MAILBOX_HEADER_SLOT],t)){}
    }
    return NULL;
}
static void* consumer(void* unused)
{
    (void)unused;
    while(atomic_load(&received)<N){
        JqTask* t=jq_mailbox_take(&boxes[JQ_MAILBOX_HEADER_SLOT]);
        if(t){assert(t->kind==JQ_ALLOC_HEADER_CLASS&&t->serial<N);free(t);atomic_fetch_add(&received,1);}
    }
    return NULL;
}
static void test_mailbox(void)
{
    for(unsigned c=0;c<12;c++)for(int enabled=0;enabled<2;enabled++){
        unsigned expect=c<5?c:c==11&&enabled?5:6;
        assert(jq_mailbox_slot(c,enabled)==expect);
    }
    pthread_t p,c[2];assert(!pthread_create(&p,NULL,producer,NULL));
    for(unsigned i=0;i<2;i++)assert(!pthread_create(&c[i],NULL,consumer,NULL));
    assert(!pthread_join(p,NULL));for(unsigned i=0;i<2;i++)assert(!pthread_join(c[i],NULL));
    assert(atomic_load(&received)==N);
    for(unsigned i=0;i<JQ_MAILBOX_CLASSES;i++)assert(!jq_mailbox_take(&boxes[i]));
    puts("PASS: class separation and 50,000 single-owner mailbox transfers");
}
static unsigned order[128],count;
static void wake(void* p){assert(count<128);order[count++]=*(unsigned*)p;}
static void test_watch(void)
{
    for(int indexed=0;indexed<2;indexed++){
        spu_coh_watch* heads[SPU_COH_WATCH_BUCKETS]={0};
        spu_coh_watch w[64]={0};unsigned ids[64],active[64]={0};
        uint32_t rng=0x39f0a457u;
        for(unsigned i=0;i<64;i++){ids[i]=i;w[i].line=(i%4u)*128u;w[i].wake=wake;w[i].opaque=&ids[i];}
        unsigned history[64],length=0;
        for(unsigned k=0;k<N;k++){
            rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;
            unsigned i=rng%64u;
            if((rng&128u)&&!active[i]){spu_coh_watch_link(heads,&w[i],indexed);history[length++]=i;active[i]=1;}
            else{
                assert(spu_coh_watch_unlink(heads,&w[i],indexed)==(int)active[i]);
                if(active[i]){unsigned j=0;while(history[j]!=i)++j;for(;j+1<length;j++)history[j]=history[j+1];--length;active[i]=0;assert(!w[i].next);}
            }
            count=0;spu_coh_watch_notify(heads,w[i].line,indexed);
            unsigned n=0;for(unsigned j=length;j>0;j--)if(w[history[j-1]].line==w[i].line){assert(n<count&&order[n]==history[j-1]);++n;}assert(n==count);
        }
    }
    puts("PASS: 100,000 watch membership/order operations (indexed and global)");
}
int main(void)
{
    test_mailbox();test_watch();
    for(unsigned i=0;i<256;i++){
        int r=spu_job_empty_coh_cleanup(i&1u,i&2u,i&4u,i&8u,i&16u,i&32u,i&64u,i&128u);
        assert(r==(i==7u));
    }
    puts("PASS: 256 private-cleanup predicate combinations");return 0;
}
