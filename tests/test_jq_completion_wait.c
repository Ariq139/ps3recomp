#define _POSIX_C_SOURCE 200809L
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#define CELL_SPURS_JQ_MAX_QUEUES 2
static pthread_mutex_t s_jq_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t global_cond = PTHREAD_COND_INITIALIZER;
static void jq_await(void) { assert(!pthread_cond_wait(&global_cond, &s_jq_mutex)); }
/* Test data substitute only the authoritative pending predicate, not the
 * production registration, sleep, selection, wake or unlink protocol. */
static struct { uint32_t id, tag; uint64_t serial; } pending[2][8];
static int jq_completion_pending(uint32_t slot, uint32_t mask,
                                 const uint64_t* target, uint32_t id)
{
    for (unsigned i = 0; i < 8; ++i) {
        if (!pending[slot][i].id) continue;
        if (id ? pending[slot][i].id == id :
            ((mask & (1u << pending[slot][i].tag)) &&
             pending[slot][i].serial <= target[pending[slot][i].tag])) return 1;
    }
    return 0;
}
#include "../libs/spurs/jq_completion_wait.h"

static void insert(unsigned slot, unsigned i, uint32_t id, uint32_t tag, uint64_t serial)
{
    pending[slot][i].id=id; pending[slot][i].tag=tag; pending[slot][i].serial=serial;
}
static unsigned retire(unsigned slot, unsigned i)
{
    uint32_t id=pending[slot][i].id, tag=pending[slot][i].tag;
    uint64_t serial=pending[slot][i].serial;
    assert(id); pending[slot][i].id=0;
    return jq_notify_targeted(slot,id,tag,serial);
}
typedef struct { uint32_t slot, mask, id; uint64_t target[32]; int done, result; } Wait;
static void* waiter(void* arg)
{
    Wait* w=arg;
    assert(!pthread_mutex_lock(&s_jq_mutex));
    w->result=jq_wait_completion_locked(w->slot,w->mask,w->target,w->id);
    w->done=1;
    assert(!pthread_mutex_unlock(&s_jq_mutex));
    return NULL;
}
static void pause_ms(void)
{
    const struct timespec t={0,1000000}; nanosleep(&t,NULL);
}
static void registered(unsigned expected)
{
    for (unsigned tries=0; tries<5000; ++tries) {
        assert(!pthread_mutex_lock(&s_jq_mutex));
        unsigned n=0;
        for (unsigned s=0;s<CELL_SPURS_JQ_MAX_QUEUES;++s)
            for (JqCompletionWaiter* w=s_jq_targeted_waiters[s];w;w=w->next) ++n;
        assert(!pthread_mutex_unlock(&s_jq_mutex));
        if (n==expected) return;
        pause_ms();
    }
    assert(!"registration timeout");
}
static void completed(Wait* w, int expected)
{
    for (unsigned tries=0; tries<5000; ++tries) {
        assert(!pthread_mutex_lock(&s_jq_mutex));
        int done=w->done, result=w->result;
        assert(!pthread_mutex_unlock(&s_jq_mutex));
        if (done) { assert(result==expected); return; }
        pause_ms();
    }
    assert(!"completion timeout");
}
int main(void)
{
    assert(!setenv("SPURS_JQ_TARGETED_WAKE","1",1));
    insert(0,0,1,7,1); insert(0,1,2,7,2); insert(0,2,3,7,3);
    insert(0,3,4,9,1); insert(1,0,1,7,1);
    Wait w[5]={{.slot=0,.mask=1u<<7,.target={[7]=2}},
               {.slot=0,.id=2}, {.slot=1,.mask=1u<<7,.target={[7]=1}},
               {.slot=0,.mask=1u<<9,.target={[9]=1}},
               {.slot=0,.mask=(1u<<7)|(1u<<9),.target={[7]=2,[9]=1}}};
    pthread_t threads[5];
    for (unsigned i=0;i<5;++i) assert(!pthread_create(&threads[i],NULL,waiter,&w[i]));
    registered(5);
    assert(!pthread_mutex_lock(&s_jq_mutex));
    assert(retire(0,1)==1); /* ID ready; oldest captured tag still outstanding. */
    assert(retire(0,2)==0); /* Later serial is outside both snapshots. */
    assert(!pthread_mutex_unlock(&s_jq_mutex));
    completed(&w[1],1); registered(4);
    assert(!pthread_mutex_lock(&s_jq_mutex));
    assert(retire(0,3)==1); /* Tag 9 ready; multi-tag waiter not yet ready. */
    assert(!pthread_mutex_unlock(&s_jq_mutex));
    completed(&w[3],1); registered(3);
    assert(!pthread_mutex_lock(&s_jq_mutex));
    assert(retire(0,0)==2); /* Both captured tag predicates now true. */
    assert(!pthread_mutex_unlock(&s_jq_mutex));
    completed(&w[0],1); completed(&w[4],1); registered(1);
    assert(!pthread_mutex_lock(&s_jq_mutex));
    assert(retire(1,0)==1);
    assert(!pthread_mutex_unlock(&s_jq_mutex));
    completed(&w[2],1);
    for (unsigned i=0;i<5;++i) assert(!pthread_join(threads[i],NULL));
    registered(0);
    /* Destroy/recreate before the signalled waiter can regain the mutex. */
    insert(0,0,1,7,1);
    Wait old={.slot=0,.id=1};
    assert(!pthread_create(&threads[0],NULL,waiter,&old)); registered(1);
    assert(!pthread_mutex_lock(&s_jq_mutex));
    assert(retire(0,0)==1); jq_completion_generation_advance(0);
    jq_completion_generation_advance(0); insert(0,0,1,7,1);
    assert(!pthread_mutex_unlock(&s_jq_mutex));
    completed(&old,0); assert(!pthread_join(threads[0],NULL)); registered(0);
    puts("JQ targeted CVs: queue/tag/id snapshots, multi-waiter retirement and slot reuse PASS");
    return 0;
}
