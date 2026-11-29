#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#define CELL_SPURS_JQ_MAX_QUEUES 16
#define JQ_BARRIER_FLAGS 3u
#define N 512

typedef struct JqTask {
    struct JqTask* next;
    unsigned queue_slot, flags, state;
    uint64_t sequence;
} JqTask;
static JqTask tasks[N];
static unsigned used;
static int jq_task_runnable(const JqTask* t)
{
    for (unsigned i = 0; i < t->sequence-1; ++i) {
        const JqTask* p = &tasks[i];
        if (p->state != 3 && p->queue_slot == t->queue_slot &&
            ((p->flags | t->flags) & JQ_BARRIER_FLAGS)) return 0;
    }
    return 1;
}
#include "../libs/spurs/jq_dispatch_heads.h"
#include "../runtime/spu/spu_immutable_fingerprint.h"

static uint32_t rng = 71;
static unsigned random_u32(void) { rng ^= rng<<13; rng ^= rng>>17; rng ^= rng<<5; return rng; }
static void scheduler(void)
{
    JqDispatchHeads h = {0};
    for (unsigned round = 0; round < 8; ++round) {
        used = 0;
        memset(tasks, 0, sizeof(tasks));
        unsigned finished = 0;
        while (finished < N) {
            if (used < N && (random_u32()%3 || !used)) {
                JqTask* t = &tasks[used];
                t->sequence = ++used;
                t->queue_slot = random_u32()%16;
                t->flags = random_u32()%5 == 0 ? 1u : 0u;
                t->state = 1;
                jq_heads_enqueue(&h, t);
            }
            JqTask* expected = NULL;
            for (unsigned i = 0; i < used; ++i)
                if (tasks[i].state == 1 && jq_task_runnable(&tasks[i])) { expected = &tasks[i]; break; }
            JqTask* got = jq_heads_take(&h);
            assert(got == expected);
            if (got) got->state = 2;
            unsigned i = random_u32()%used;
            if (tasks[i].state == 2) { tasks[i].state = 3; ++finished; }
        }
        assert(!h.active && !jq_heads_take(&h));
    }
}
static unsigned char bytes[4096];
static atomic_uint calls;
static spu_immutable_fingerprint fp;
static uint64_t hash(const void* p, size_t n)
{
    atomic_fetch_add_explicit(&calls, 1, memory_order_relaxed);
    uint64_t h = 1469598103934665603ULL;
    const unsigned char* b = p;
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ULL;
    return h;
}
static uint64_t expected;
static void* worker(void* unused)
{
    (void)unused;
    for (unsigned i = 0; i < 2000; ++i)
        assert(spu_immutable_fingerprint_get(&fp, bytes, sizeof(bytes), hash) == expected);
    return NULL;
}
static void fingerprints(void)
{
    memset(bytes, 0x5a, sizeof(bytes));
    spu_immutable_fingerprint_init(&fp);
    expected = hash(bytes, sizeof(bytes));
    atomic_store(&calls, 0);
    pthread_t threads[8];
    for (unsigned i = 0; i < 8; ++i) assert(!pthread_create(&threads[i], NULL, worker, NULL));
    for (unsigned i = 0; i < 8; ++i) assert(!pthread_join(threads[i], NULL));
    unsigned n = atomic_load(&calls);
    assert(n >= 1 && n <= 8);
    worker(NULL);
    assert(atomic_load(&calls) == n);
    /* A replacement image is a new lifetime even at the same address. */
    bytes[sizeof(bytes)-1] ^= 1;
    spu_immutable_fingerprint_init(&fp);
    assert(spu_immutable_fingerprint_get(&fp, bytes, sizeof(bytes), hash) != expected);
}
int main(void)
{
    scheduler(); fingerprints(); puts("JQ helper tests passed"); return 0;
}
