/*
 * ps3recomp - cellSpursJq HLE implementation
 *
 * SPURS Job Queue — manages job submission and tracking.
 * Bounded asynchronous worker pool for lifted SPU job descriptors.
 * A single worker is the conservative default; concurrent lanes require
 * explicit opt-in until other SPU runtime global state is audited.
 */

#include "cellSpursJq.h"
#include "../../runtime/ppu/ppu_memory.h"   /* GUEST_PTR, vm_write*: guest EA -> host pointer */
#include "../../runtime/spu/spu_workload.h"
#include "../../runtime/spu/spu_immutable_fingerprint.h"
#include "../../runtime/memory/vm_watch_hooks.h"
#include "../system/sysPrxForUser.h"
#include "ps3emu/ps3_ftrace.h"
#include <stdio.h>
#include <stdlib.h>
#include "../../include/ps3emu/ps3_opt_env.h"
#include "../../include/ps3emu/ps3_host_sched.h"
#include "../../include/ps3emu/thread_name.h"
#include "jq_scheduler_policy.h"
#include <string.h>
#include <stdatomic.h>
#include <stdint.h>
#include <assert.h>
#ifdef _WIN32
# include <windows.h>
#else
# include <pthread.h>
#endif

/* All queue, port, job-id, and pending-job state is protected by the pool
 * mutex, including in synchronous-compatibility mode. Never hold it while
 * calling lifted SPU code or guest memory callbacks. */
#define JQ_WORKER_MAX 6
#define CELL_SPURS_JQ_MAX_PORTS 64

#include "jq_id_index.h"
typedef struct JqImage JqImage;
enum { JQ_FLAG_SYNC_JOB=1u, JQ_FLAG_EXCLUSIVE_JOB=2u, JQ_FLAG_NON_BLOCKING=4u };
#define JQ_BARRIER_FLAGS (JQ_FLAG_SYNC_JOB | JQ_FLAG_EXCLUSIVE_JOB)
typedef struct JqTask JqTask;
struct JqTask {
    JqTask* next; /* worker dispatch list (global or per queue) */
    JqTask *pending_prev, *pending_next;
    JqTask *barrier_prev, *barrier_next;
    JqTask *tag_prev, *tag_next;
    u32 queue_slot, tag, id, job_ea, descriptor_size, binary_size;
    uint64_t tag_serial;
    u32 owned_descriptor, descriptor_slot_hint, flags, pending_index;
    uint64_t sequence;
    uint8_t descriptor[256];
    const uint8_t* binary;
    JqImage* image;
};
typedef struct {
    int in_use, accepting, copy_sync_active;
    u32 handle_ea, maxJobs, jobCount, nextJobId, submitCount, completeCount;
    u32 completedIds[CELL_SPURS_JQ_MAX_JOBS];
    s32 completionCodes[CELL_SPURS_JQ_MAX_JOBS];
    u32 completedHead;
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
    JqIdIndex pending_ids,completed_ids;
#endif
    /* Dense, unordered set of queued and executing jobs. Sequence and tag
     * serials, not array positions, define guest-visible ordering. */
    JqTask* pending[CELL_SPURS_JQ_MAX_JOBS];
    /* Ordered by submission sequence, including currently executing jobs. */
    JqTask *pending_head, *pending_tail;
    JqTask *barrier_head, *barrier_tail;
    /* Each tag list is ordered by submission serial, including executing
     * tasks. The oldest outstanding serial is sufficient for a snapshot wait. */
    JqTask *tag_head[32], *tag_tail[32];
    u32 pending_tag_mask;
} JqState;
typedef struct { int in_use; u32 port_ea, queue_slot; } JqPortState;

static JqState s_queues[CELL_SPURS_JQ_MAX_QUEUES];
static JqPortState s_ports[CELL_SPURS_JQ_MAX_PORTS];
/* Pool-lock protected, validated direct-mapped hints. Collisions are misses;
 * table entries are authoritative, including after destroy/rebind/reuse. */
static unsigned char s_port_hint[128];
static atomic_uint s_active_job_dispatches;
static atomic_int s_queue_shutdown_requested;
static atomic_uint_fast64_t s_tag_submitted[CELL_SPURS_JQ_MAX_QUEUES][32];
static atomic_uint_fast64_t s_tag_completed[CELL_SPURS_JQ_MAX_QUEUES][32];
static uint64_t s_task_sequence;
static JqTask* s_task_head;
static JqTask* s_task_tail;
static int s_pool_workers, s_pool_stopping;
static unsigned s_waiting_tasks;

/* All callers hold the pool lock. Do not signal a single arbitrary worker:
 * worker zero may be barred by an in-flight synchronous fallback. */
static int jq_selective_wake(void)
{
    static int cached = -1;
    if (cached < 0) {
        cached = jq_scheduler_option("SPURS_JQ_SELECTIVE_WAKE");
    }
    return cached;
}
/* Worker 0 and synchronous fallbacks both expose logical SPU 0 to jobs.
 * Protect that identity across queues, including allocation-failure fallback. */
static int s_jq_spu0_busy;
/* These counts are changed with s_jq_mutex held before/after each wait.
 * Avoid adding two needless OS broadcasts to every completion. */
static unsigned s_jq_completion_waiters, s_jq_worker_waiters, s_jq_producer_waiters;
static int jq_worker_wake_needed(void);
#ifdef _WIN32
static SRWLOCK s_jq_mutex = SRWLOCK_INIT;
static CONDITION_VARIABLE s_jq_cond = CONDITION_VARIABLE_INIT;
static CONDITION_VARIABLE s_jq_worker_cond = CONDITION_VARIABLE_INIT;
static CONDITION_VARIABLE s_jq_producer_cond = CONDITION_VARIABLE_INIT;
static HANDLE s_jq_threads[JQ_WORKER_MAX];
/* Both experiments use the pool mutex for registration, notification and
 * predicate checks. Worker 0 can be ineligible during a synchronous lease. */
static CONDITION_VARIABLE s_jq_worker_cv[JQ_WORKER_MAX];
static CONDITION_VARIABLE s_jq_producer_cv[CELL_SPURS_JQ_MAX_QUEUES];
static unsigned s_jq_parked_workers, s_jq_signalled_workers, s_jq_wake_cursor;
static unsigned s_jq_producer_count[CELL_SPURS_JQ_MAX_QUEUES];
static int jq_worker_wake_enabled(void) {
    static int mode = -1;
    if (mode < 0) {
        mode = jq_scheduler_option("SPURS_JQ_WORKER_WAKE");
        if (mode) for (unsigned i = 0; i < JQ_WORKER_MAX; ++i)
            InitializeConditionVariable(&s_jq_worker_cv[i]);
    }
    return mode;
}
static int jq_producer_wake_enabled(void) {
    static int mode = -1;
    if (mode < 0) {
        mode = jq_scheduler_option("SPURS_JQ_PRODUCER_WAKE");
        if (mode) for (unsigned i = 0; i < CELL_SPURS_JQ_MAX_QUEUES; ++i)
            InitializeConditionVariable(&s_jq_producer_cv[i]);
    }
    return mode;
}
static void jq_lock(void) { AcquireSRWLockExclusive(&s_jq_mutex); }
static void jq_unlock(void) { ReleaseSRWLockExclusive(&s_jq_mutex); }
static void jq_notify_workers(void) {
    if (!s_jq_worker_waiters || !jq_worker_wake_needed()) return;
    if (!jq_worker_wake_enabled()) { WakeAllConditionVariable(&s_jq_worker_cond); return; }
    if (s_pool_stopping) {
        for (unsigned i = 0; i < JQ_WORKER_MAX; ++i)
            if (s_jq_parked_workers & (1u << i)) WakeConditionVariable(&s_jq_worker_cv[i]);
        return;
    }
    if (!s_waiting_tasks) return;
    unsigned eligible = s_jq_parked_workers & ~s_jq_signalled_workers;
    if (s_jq_spu0_busy) eligible &= ~1u;
    for (unsigned n = 0; n < JQ_WORKER_MAX; ++n) {
        unsigned i = (s_jq_wake_cursor + n) % JQ_WORKER_MAX;
        if (!(eligible & (1u << i))) continue;
        s_jq_signalled_workers |= 1u << i;
        s_jq_wake_cursor = (i + 1u) % JQ_WORKER_MAX;
        WakeConditionVariable(&s_jq_worker_cv[i]);
        break;
    }
}
static void jq_notify_producers(unsigned slot) {
    if (!s_jq_producer_waiters) return;
    if (!jq_producer_wake_enabled()) { WakeAllConditionVariable(&s_jq_producer_cond); return; }
    if (slot < CELL_SPURS_JQ_MAX_QUEUES) {
        if (s_jq_producer_count[slot]) WakeAllConditionVariable(&s_jq_producer_cv[slot]);
    } else {
        for (unsigned i = 0; i < CELL_SPURS_JQ_MAX_QUEUES; ++i)
            if (s_jq_producer_count[i]) WakeAllConditionVariable(&s_jq_producer_cv[i]);
    }
}
static void jq_notify(unsigned slot) {
    if (s_jq_completion_waiters) WakeAllConditionVariable(&s_jq_cond);
    if (!jq_selective_wake() || s_waiting_tasks || s_pool_stopping) jq_notify_workers();
    jq_notify_producers(slot);
}
static void jq_await(void) { ++s_jq_completion_waiters; SleepConditionVariableSRW(&s_jq_cond, &s_jq_mutex, INFINITE, 0); --s_jq_completion_waiters; }
static void jq_await_worker(unsigned worker) {
    ++s_jq_worker_waiters;
    if (jq_worker_wake_enabled()) {
        const unsigned bit = 1u << worker;
        s_jq_parked_workers |= bit;
        SleepConditionVariableSRW(&s_jq_worker_cv[worker], &s_jq_mutex, INFINITE, 0);
        s_jq_parked_workers &= ~bit;
        s_jq_signalled_workers &= ~bit;
    } else SleepConditionVariableSRW(&s_jq_worker_cond, &s_jq_mutex, INFINITE, 0);
    --s_jq_worker_waiters;
}
static void jq_await_producer(unsigned slot) {
    ++s_jq_producer_waiters;
    if (jq_producer_wake_enabled()) {
        ++s_jq_producer_count[slot];
        SleepConditionVariableSRW(&s_jq_producer_cv[slot], &s_jq_mutex, INFINITE, 0);
        --s_jq_producer_count[slot];
    } else SleepConditionVariableSRW(&s_jq_producer_cond, &s_jq_mutex, INFINITE, 0);
    --s_jq_producer_waiters;
}
#else
static pthread_mutex_t s_jq_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_jq_cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t s_jq_worker_cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t s_jq_producer_cond = PTHREAD_COND_INITIALIZER;
static pthread_t s_jq_threads[JQ_WORKER_MAX];
static void jq_lock(void) { pthread_mutex_lock(&s_jq_mutex); }
static void jq_unlock(void) { pthread_mutex_unlock(&s_jq_mutex); }
static void jq_notify_workers(void) {
    if (s_jq_worker_waiters && jq_worker_wake_needed()) pthread_cond_broadcast(&s_jq_worker_cond);
}
static void jq_notify_producers(unsigned slot) { (void)slot; if (s_jq_producer_waiters) pthread_cond_broadcast(&s_jq_producer_cond); }
static void jq_notify(unsigned slot) {
    if (s_jq_completion_waiters) pthread_cond_broadcast(&s_jq_cond);
    if (!jq_selective_wake() || s_waiting_tasks || s_pool_stopping) jq_notify_workers();
    jq_notify_producers(slot);
}
static void jq_await(void) { ++s_jq_completion_waiters; pthread_cond_wait(&s_jq_cond, &s_jq_mutex); --s_jq_completion_waiters; }
static void jq_await_worker(unsigned worker) { (void)worker; ++s_jq_worker_waiters; pthread_cond_wait(&s_jq_worker_cond, &s_jq_mutex); --s_jq_worker_waiters; }
static void jq_await_producer(unsigned slot) { (void)slot; ++s_jq_producer_waiters; pthread_cond_wait(&s_jq_producer_cond, &s_jq_mutex); --s_jq_producer_waiters; }
#endif

static void jq_trace_port2(const char* op, u32 port_ea, u32 queue_ea,
                           u32 job_ea, u32 descriptor_size,
                           u32 descriptor_pool_size, u32 tag,
                           int slot, s32 rc)
{
    static atomic_uint emitted;
    if (!getenv("SPURS_JQ_TRACE")) return;
    if (atomic_fetch_add_explicit(&emitted, 1, memory_order_relaxed) >= 64) return;
    fprintf(stderr,
            "[spurs-jq] %s port=%08X align=%u queue=%08X job=%08X "
            "desc=%u pool=%u tag=%u slot=%d rc=%08X\n",
            op, port_ea, port_ea & (CELL_SPURS_JQ_PORT2_ALIGN - 1u),
            queue_ea, job_ea, descriptor_size, descriptor_pool_size, tag,
            slot, (u32)rc);
}

static int jq_requested_workers(void)
{
    /* Opt out with 0; 1 is an asynchronous PPU/offload lane. Multiple lanes
     * may expose other titles' non-thread-safe SPU globals: opt in deliberately. */
    static atomic_int cached = ATOMIC_VAR_INIT(-1);
    int value = atomic_load_explicit(&cached, memory_order_acquire);
    if (value < 0) {
        const char* e = getenv("SPURS_JQ_WORKERS");
        int n = e ? atoi(e) : 1;
        if (n < 0) n = 0;
        if (n > JQ_WORKER_MAX) n = JQ_WORKER_MAX;
        atomic_store_explicit(&cached, n, memory_order_release);
        value = n;
    }
    return value;
}
static s32 jq_status_for_id(const JqState* q, u32 id)
{
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
    int slot=jq_id_find(&q->completed_ids,id);
    if(slot==-1) return (s32)CELL_SPURS_JQ_ERROR_JOB_NOT_FOUND;
    if(slot>=0 && (u32)slot<CELL_SPURS_JQ_MAX_JOBS && q->completedIds[slot]==id)
        return q->completionCodes[slot];
#endif
    for (u32 i = 0; i < CELL_SPURS_JQ_MAX_JOBS; ++i)
        if (q->completedIds[i] == id) return q->completionCodes[i];
    return (s32)CELL_SPURS_JQ_ERROR_JOB_NOT_FOUND;
}
/* Pool lock held; callers have checked capacity. Each pending task stores
 * its own index so completion can compact the set in constant time. */
static void jq_pending_insert(JqState* q, JqTask* t)
{
    assert(t && q->jobCount < CELL_SPURS_JQ_MAX_JOBS);
    assert(q->pending[q->jobCount] == NULL);
    t->pending_index = q->jobCount;
    q->pending[q->jobCount++] = t;
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
    jq_id_insert(&q->pending_ids,t->id,t->pending_index);
#endif

    t->pending_prev = q->pending_tail;
    t->pending_next = NULL;
    if (q->pending_tail) q->pending_tail->pending_next = t;
    else q->pending_head = t;
    q->pending_tail = t;

    const u32 tag = t->tag;
    t->tag_prev = q->tag_tail[tag];
    t->tag_next = NULL;
    if (q->tag_tail[tag]) q->tag_tail[tag]->tag_next = t;
    else q->tag_head[tag] = t;
    q->tag_tail[tag] = t;
    q->pending_tag_mask |= 1u << tag;

    if (t->flags & JQ_BARRIER_FLAGS) {
        t->barrier_prev = q->barrier_tail;
        t->barrier_next = NULL;
        if (q->barrier_tail) q->barrier_tail->barrier_next = t;
        else q->barrier_head = t;
        q->barrier_tail = t;
    }
}
static void jq_pending_remove(JqState* q, JqTask* t)
{
    assert(t && q->jobCount && t->pending_index < q->jobCount);
    assert(q->pending[t->pending_index] == t);
    const u32 last = --q->jobCount;
    const u32 index = t->pending_index;
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
    jq_id_remove(&q->pending_ids,t->id,index);
#endif
    if (index != last) {
        JqTask* moved = q->pending[last];
        q->pending[index] = moved;
        moved->pending_index = index;
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
        jq_id_remove(&q->pending_ids,moved->id,last);
        jq_id_insert(&q->pending_ids,moved->id,index);
#endif
    }
    q->pending[last] = NULL;

    if (t->pending_prev) t->pending_prev->pending_next = t->pending_next;
    else q->pending_head = t->pending_next;
    if (t->pending_next) t->pending_next->pending_prev = t->pending_prev;
    else q->pending_tail = t->pending_prev;

    const u32 tag = t->tag;
    if (t->tag_prev) t->tag_prev->tag_next = t->tag_next;
    else q->tag_head[tag] = t->tag_next;
    if (t->tag_next) t->tag_next->tag_prev = t->tag_prev;
    else q->tag_tail[tag] = t->tag_prev;
    if (!q->tag_head[tag]) q->pending_tag_mask &= ~(1u << tag);
    t->tag_prev = t->tag_next = NULL;

    if (t->flags & JQ_BARRIER_FLAGS) {
        if (t->barrier_prev) t->barrier_prev->barrier_next = t->barrier_next;
        else q->barrier_head = t->barrier_next;
        if (t->barrier_next) t->barrier_next->barrier_prev = t->barrier_prev;
        else q->barrier_tail = t->barrier_prev;
    }
    t->pending_prev = t->pending_next = NULL;
    t->barrier_prev = t->barrier_next = NULL;
}
static int jq_pending_id(const JqState* q, u32 id)
{
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
    const int slot=jq_id_find(&q->pending_ids,id);
    if(slot==-1) return 0;
    if(slot>=0 && (u32)slot<q->jobCount && q->pending[slot]->id==id) return 1;
#endif
    for (u32 i = 0; i < q->jobCount; ++i)
        if (q->pending[i]->id == id) return 1;
    return 0;
}
static int jq_pending_tag_before(u32 slot, u32 mask, const uint64_t target[32])
{
    const JqState* q = &s_queues[slot];
    /* No scan of the outstanding task set. Later submissions cannot
     * extend an existing wait; out-of-order completion only unlinks tasks. */
    mask &= q->pending_tag_mask;
    for (u32 tag = 0; mask; ++tag, mask >>= 1) {
        if ((mask & 1u) && q->tag_head[tag]->tag_serial <= target[tag])
            return 1;
    }
    return 0;
}
#include "jq_sync_snapshot.h"

static int jq_completion_pending(uint32_t slot, uint32_t mask,
                                 const uint64_t* target, uint32_t id)
{
    return id ? jq_pending_id(&s_queues[slot], id) :
                jq_pending_tag_before(slot, mask, target);
}
/* Optional host priority donation for actual executing target jobs only.
 * The pool lock pins task, waiter generation and worker handles across
 * each transition. Synchronous CopyPush never inherits worker priority. */
static void jq_waiter_changed(unsigned slot);
#define JQ_WAITER_CHANGED(slot) jq_waiter_changed(slot)
#include "jq_completion_wait.h"
#undef JQ_WAITER_CHANGED
#ifdef _WIN32
#include "jq_priority_state.h"
typedef struct { JqTask* task; JqPriorityState priority; int configured,explicit_priority; } JqHostBoost;
static JqHostBoost s_jq_boost[JQ_WORKER_MAX];
static int jq_host_boost_enabled(void)
{
    static int mode=-1;
    if(mode<0){
        const char* e=ps3_opt_env("SPURS_JQ_WAIT_BOOST");
        mode=e&&!strcmp(e,"1");
    }
    return mode;
}
static int jq_host_boost_lazy_enabled(void)
{
    static int mode=-1;
    if(mode<0){
        const char* e=ps3_opt_env("SPURS_JQ_LAZY_BOOST");
        mode=e&&!strcmp(e,"1");
    }
    return mode;
}
static int jq_host_boost_target(const JqTask* t)
{
    unsigned slot=t->queue_slot;
    for(const JqCompletionWaiter* w=s_jq_targeted_waiters[slot];w;w=w->next)
        if(w->generation==s_jq_queue_generation[slot] &&
           (w->id?w->id==t->id:((w->mask&(1u<<t->tag))&&t->tag_serial<=w->target[t->tag])))
            return 1;
    return 0;
}
static void jq_host_boost_set(unsigned worker,int desired)
{
    JqHostBoost* b=&s_jq_boost[worker];
    if(!b->task)return;
    if(!jq_priority_apply(&b->priority,s_jq_threads[worker],desired)){
        static int reported;
        if(!reported){reported=1;fprintf(stderr,"[jq-boost] SetThreadPriority failed: %lu\n",(unsigned long)GetLastError());}
    }
}
static void jq_host_boost_refresh(unsigned slot)
{
    if(!jq_host_boost_enabled())return;
    for(unsigned i=0;i<JQ_WORKER_MAX;i++){
        JqHostBoost* b=&s_jq_boost[i];
        if(b->task&&b->task->queue_slot==slot)jq_host_boost_set(i,jq_host_boost_target(b->task));
    }
}
static void jq_host_boost_begin(unsigned worker,JqTask* task)
{
    if(!jq_host_boost_enabled())return;
    JqHostBoost* b=&s_jq_boost[worker];
    /* Explicit per-role priority, including empty, opts out of donation. */
    if(b->priority.disabled){
        (void)jq_priority_restore(&b->priority,GetCurrentThread());
        return;
    }
    if(!b->configured){
        b->explicit_priority=ps3_host_role_env("JQ",(int)worker,"PRIORITY")!=NULL;
        b->configured=1;
    }
    if(b->explicit_priority)return;
    jq_priority_begin(&b->priority,s_jq_threads[worker],jq_host_boost_lazy_enabled());
    b->task=task;
    jq_host_boost_set(worker,jq_host_boost_target(task));
}
static void jq_host_boost_end(unsigned worker)
{
    if(!jq_host_boost_enabled())return;
    JqHostBoost* b=&s_jq_boost[worker];
    if(!b->task)return;
    jq_host_boost_set(worker,0);
    /* Retry restoration on the current worker. An OS failure disables
     * future donation for this worker; it must not abort a guest job or
     * silently turn a leaked boost into the next job's base priority. */
    if(!jq_priority_restore(&b->priority,GetCurrentThread()))
        fprintf(stderr,"[jq-boost] restore failed; donation disabled for worker %u\n",worker);
    b->task=NULL;
}
#endif

static void jq_ready_refresh_locked(unsigned q);

/* Both sync and async completions use this path under the lock. */
static void jq_finish_locked(JqTask* t, s32 status)
{
    JqState* q = &s_queues[t->queue_slot];
    jq_pending_remove(q, t);
    jq_ready_refresh_locked(t->queue_slot);
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
    jq_id_remove(&q->completed_ids,q->completedIds[q->completedHead],q->completedHead);
    jq_id_insert(&q->completed_ids,t->id,q->completedHead);
#endif
    q->completedIds[q->completedHead] = t->id;
    q->completionCodes[q->completedHead] = status;
    q->completedHead = (q->completedHead + 1u) % CELL_SPURS_JQ_MAX_JOBS;
    q->completeCount++;
    atomic_fetch_add_explicit(&s_tag_completed[t->queue_slot][t->tag], 1,
                              memory_order_release);
    atomic_fetch_sub_explicit(&s_active_job_dispatches, 1,
                              memory_order_acq_rel);
    jq_notify_targeted(t->queue_slot, t->id, t->tag, t->tag_serial);
    jq_notify(t->queue_slot);
    /* Completion is recorded after publishing the state and notifying waiters.
     * Waiters still have to reacquire the pool lock before returning. */
    if (PS3_FT_ON()) { const uint64_t now = ps3_ft_now();
        ps3_ft_span(PS3_FT_JQ_COMPLETE, t->queue_slot, t->id,
                    (u32)status, now, now); }
}
extern int32_t ps3_guest_memory_alloc(uint32_t, uint32_t, uint32_t*);
extern int32_t ps3_guest_memory_free(uint32_t);
extern int32_t ps3_guest_memory_alloc_descriptor(const void*, uint32_t, uint32_t*, uint32_t*);
extern int32_t ps3_guest_memory_free_descriptor(uint32_t, uint32_t);

static int jq_descriptor_recycle_enabled(void)
{
    static atomic_int cached;
    int mode = atomic_load_explicit(&cached, memory_order_relaxed);
    if (!mode) {
        const char* e = ps3_opt_env("SPURS_JQ_DESCRIPTOR_RECYCLE");
        mode = e && !strcmp(e, "1") ? 2 : 1;
        atomic_store_explicit(&cached, mode, memory_order_relaxed);
    }
    return mode == 2;
}

/* Bounded directory of immutable snapshots. Normally slots are non-owning.
 * Optional idle retention owns at most 64 payloads of at most 64 KiB each.
 * Collisions only lose reuse, never invalidate an in-flight job. */
#define JQ_IMAGE_SLOTS 64u
struct JqImage {
    u32 ea, size, refs, slot;
    spu_immutable_fingerprint fingerprint;
    uint64_t watch_epoch; /* immutable once published */
    uint8_t bytes[];
};
static JqImage* s_jq_images[JQ_IMAGE_SLOTS];
#include "jq_image_directory.h"

static int jq_persist_images(void)
{
    static atomic_int cached;
    int on = atomic_load_explicit(&cached, memory_order_relaxed);
    if (!on) {
        const char* e = ps3_opt_env("SPURS_JQ_PERSIST_IMAGES");
        on = e && !strcmp(e, "1") ? 2 : 1;
        atomic_store_explicit(&cached, on, memory_order_relaxed);
    }
    return on == 2;
}

static int jq_share_images(void)
{
    static atomic_int cached;
    int on = atomic_load_explicit(&cached, memory_order_relaxed);
    if (!on) {
        const char* e = ps3_opt_env("SPURS_JQ_SHARE_IMAGES");
        on = e && !strcmp(e, "1") ? 2 : 1;
        atomic_store_explicit(&cached, on, memory_order_relaxed);
    }
    return on == 2;
}

/* Optional independent resource lock. No resource-locked path acquires the
 * scheduler lock. Shutdown uses scheduler -> resources and the published
 * stopping flag; all image refs and recycle lists share this one domain. */
#ifdef _WIN32
static SRWLOCK s_jq_resource_mutex=SRWLOCK_INIT;
#else
static pthread_mutex_t s_jq_resource_mutex=PTHREAD_MUTEX_INITIALIZER;
#endif
static int jq_split_resources(void)
{
    static atomic_int mode;
    int v=atomic_load_explicit(&mode,memory_order_relaxed);
    if(!v){
        v=jq_scheduler_option("SPURS_JQ_RESOURCE_LOCK")?2:1;
        atomic_store_explicit(&mode,v,memory_order_relaxed);}
    return v==2;
}
static void jq_resources_lock(void)
{
    if(!jq_split_resources()){jq_lock();return;}
#ifdef _WIN32
    AcquireSRWLockExclusive(&s_jq_resource_mutex);
#else
    pthread_mutex_lock(&s_jq_resource_mutex);
#endif
}
static void jq_resources_unlock(void)
{
    if(!jq_split_resources()){jq_unlock();return;}
#ifdef _WIN32
    ReleaseSRWLockExclusive(&s_jq_resource_mutex);
#else
    pthread_mutex_unlock(&s_jq_resource_mutex);
#endif
}

static void jq_image_release(JqImage* image)
{
    if (!image) return;
    jq_resources_lock();
    const int destroy = jq_directory_drop(s_jq_images, image, jq_persist_images(),
        atomic_load_explicit(&s_queue_shutdown_requested, memory_order_acquire));
    jq_resources_unlock();
    if (destroy) free(image);
}
static unsigned jq_image_ways(void)
{
    static atomic_int mode;
    int n=atomic_load_explicit(&mode,memory_order_relaxed);
    if(!n) {
        const char* e=ps3_opt_env("SPURS_JQ_IMAGE_ASSOC");
        n=e && !strcmp(e,"1")?4:1;
        atomic_store_explicit(&mode,n,memory_order_relaxed);
    }
    return (unsigned)n;
}
static JqImage* jq_image_capture(u32 ea, u32 size)
{
    const u32 hash = ((ea >> 4) ^ (ea >> 16) ^ (size >> 4)) & (JQ_IMAGE_SLOTS - 1u);
    const unsigned ways=jq_image_ways();
    jq_resources_lock();
    const u32 slot=jq_directory_choose(s_jq_images,hash,ways,ea,size);
    JqImage* old = s_jq_images[slot];
    if (old && old->ea == ea && old->size == size && old->refs != UINT32_MAX)
        ++old->refs;
    else old = NULL;
    jq_resources_unlock();
    /* Guest reads outside the queue lock (may fault); pin protects snapshot.
     * The title must synchronize binary writes with submission, as for memcpy. */
    static atomic_int watch_mode;
    int mode=atomic_load_explicit(&watch_mode,memory_order_relaxed);
    if(!mode) {
        const char* e=ps3_opt_env("SPURS_JQ_IMAGE_WATCH");
        mode=e && !strcmp(e,"1")?2:1;
        atomic_store_explicit(&watch_mode,mode,memory_order_relaxed);
    }
    /* Exact immutable snapshots still define identity. A clean watch was
     * armed before the original copy and published only after that copy.
     * Keep a periodic byte-for-byte audit and globally fall back if a
     * supposedly clean epoch disagrees with the old immutable image. */
    static atomic_uint audits;
    static atomic_int watch_failed;
    if (old && mode==2 && !atomic_load_explicit(&watch_failed,memory_order_relaxed) &&
        vm_watch_stamp_clean(ea,size,old->watch_epoch)) {
        if((atomic_fetch_add_explicit(&audits,1,memory_order_relaxed)&15u)!=0) return old;
        if(!memcmp(old->bytes,vm_base+ea,size)) return old;
        if(vm_watch_stamp_clean(ea,size,old->watch_epoch))
            atomic_store_explicit(&watch_failed,1,memory_order_relaxed);
    }
    if (old && !memcmp(old->bytes, vm_base + ea, size)) return old;
    jq_image_release(old);
    JqImage* image = (JqImage*)malloc(sizeof(*image) + (size_t)size);
    if (!image) return NULL;
    image->ea = ea; image->size = size; image->slot = slot; image->refs = 1;
    spu_immutable_fingerprint_init(&image->fingerprint);
    image->watch_epoch=0;
    if(mode==2 && size>=4096u && size<=65536u &&
       !atomic_load_explicit(&watch_failed,memory_order_relaxed))
        image->watch_epoch=vm_watch_arm_writable(ea,size);
    memcpy(image->bytes, vm_base + ea, size);
    if(!vm_watch_stamp_clean(ea,size,image->watch_epoch)) image->watch_epoch=0;
    jq_resources_lock();
    /* A competing publisher may have occupied the original slot while
     * bytes were copied. Select again in the same set under the lock. */
    image->slot=jq_directory_choose(s_jq_images,hash,ways,ea,size);
    JqImage* evicted = jq_directory_publish(s_jq_images, image,
        jq_persist_images() && atomic_load_explicit(&s_queue_shutdown_requested, memory_order_acquire));
    jq_resources_unlock();
    free(evicted);
    return image;
}

/* Optional bounded allocation recycling. The allocation is private until
 * jq_free_task, after its pending entry has retired and guest-owned copy has
 * been freed. The existing queue mutex protects the pool as well; allocation
 * and disposal callers run outside that lock. */
#define JQ_ALLOC_HEADER_CLASS 11u /* no inline image storage */
#define JQ_ALLOC_CLASSES 12u /* 256 B through 256 KiB, plus exact header */
#define JQ_ALLOC_PER_CLASS 2u
static JqTask* s_alloc_free[JQ_ALLOC_CLASSES];
static unsigned s_alloc_count[JQ_ALLOC_CLASSES];
/* One cross-thread retirement mailbox per worker and small size class.
 * A producer takes exclusive ownership by exchange. Only joined workers
 * publish, so shutdown can empty all remaining slots after joining. */
#include "jq_header_mailbox.h"
static _Atomic(JqTask*) s_worker_mailbox[JQ_WORKER_MAX][JQ_MAILBOX_CLASSES];
static int jq_worker_mailbox_enabled(void) {
    static atomic_int mode;
    int v = atomic_load_explicit(&mode, memory_order_relaxed);
    if (!v) {
        const char* e = ps3_opt_env("SPURS_JQ_WORKER_MAILBOX");
        v = e && !strcmp(e, "1") ? 2 : 1;
        atomic_store_explicit(&mode, v, memory_order_relaxed);
    }
    return v == 2;
}

static int jq_header_mailbox_enabled(void)
{
    static atomic_int mode;
    int v=atomic_load_explicit(&mode,memory_order_relaxed);
    if(!v){
        const char* e=ps3_opt_env("SPURS_JQ_HEADER_MAILBOX");
        v=e&&!strcmp(e,"1")?2:1;
        atomic_store_explicit(&mode,v,memory_order_relaxed);
    }
    return v==2;
}
static int jq_recycle_enabled(void)
{
    static atomic_int cached;
    int value = atomic_load_explicit(&cached, memory_order_relaxed);
    if (!value) {
        const char* e = ps3_opt_env("SPURS_JQ_ALLOC_RECYCLE");
        value = e && !strcmp(e, "1") ? 2 : 1;
        atomic_store_explicit(&cached, value, memory_order_relaxed);
    }
    return value == 2;
}
static unsigned jq_alloc_class(u32 bytes)
{
    if (!bytes) return JQ_ALLOC_HEADER_CLASS;
    unsigned c = 0;
    while (bytes > (256u << c)) ++c; /* caller validated 1..0x40000 */
    return c;
}
static JqTask* jq_alloc_task(u32 bytes)
{
    if (!jq_recycle_enabled()) return (JqTask*)malloc(sizeof(JqTask) + bytes);
    const unsigned c = jq_alloc_class(bytes);
    const unsigned slot=jq_mailbox_slot(c,c==JQ_ALLOC_HEADER_CLASS&&jq_header_mailbox_enabled());
    if (slot < JQ_MAILBOX_CLASSES && jq_worker_mailbox_enabled())
        for (unsigned w = 0; w < JQ_WORKER_MAX; ++w) {
            JqTask* cached=jq_mailbox_take(&s_worker_mailbox[w][slot]);
            if (cached) return cached;
        }
    jq_resources_lock();
    JqTask* t = s_alloc_free[c];
    if (t) {
        s_alloc_free[c] = t->next;
        --s_alloc_count[c];
    }
    jq_resources_unlock();
    return t ? t : (JqTask*)malloc(sizeof(JqTask) + (c == JQ_ALLOC_HEADER_CLASS ? 0u : (256u << c)));
}
#include "jq_task_retire.h"

static void jq_free_task_worker(JqTask* t, unsigned worker)
{
    if (!t) return;
    if (t->owned_descriptor) {
        if (t->descriptor_slot_hint)
            ps3_guest_memory_free_descriptor(t->owned_descriptor, t->descriptor_slot_hint);
        else ps3_guest_memory_free(t->owned_descriptor);
    }
    JqImage* image = t->image;
    const int recycle = jq_recycle_enabled();
    if (recycle && !image && worker < JQ_WORKER_MAX && jq_worker_mailbox_enabled() &&
        !atomic_load_explicit(&s_queue_shutdown_requested, memory_order_acquire)) {
        const unsigned c = jq_alloc_class(t->binary_size);
        if (c < JQ_MAILBOX_INLINE_CLASSES &&
            jq_mailbox_offer(&s_worker_mailbox[worker][c],t)) return;
    }
    if (!image && !recycle) {
        free(t);
        return;
    }
    /* Shared-image headers have their own size class. Release the image
     * reference and recycle the private task in one pool-lock acquisition. */
    const unsigned c = recycle ? jq_alloc_class(image ? 0u : t->binary_size) : 0u;
    /* The image reference MUST retire under its original resource lock.
     * Only then may an exact-size private header cross to a producer. If
     * our mailbox is occupied, preserve the combined locked recycler. */
    const int header_mailbox=recycle&&image&&worker<JQ_WORKER_MAX&&
        jq_worker_mailbox_enabled()&&jq_header_mailbox_enabled()&&
        !atomic_load_explicit(&s_queue_shutdown_requested,memory_order_acquire)&&
        !atomic_load_explicit(&s_worker_mailbox[worker][JQ_MAILBOX_HEADER_SLOT],memory_order_relaxed);
    jq_resources_lock();
    const unsigned retired = jq_retire_locked(t, c, recycle&&!header_mailbox,
        image && jq_persist_images(),
        atomic_load_explicit(&s_queue_shutdown_requested, memory_order_acquire));
    jq_resources_unlock();
    /* No access to a recycled task after unlocking. Free only objects
     * whose ownership was returned by the retirement operation. */
    if (retired & JQ_RETIRE_FREE_IMAGE) free(image);
    if(header_mailbox){
        t->image=NULL;t->binary=NULL;
        if(!atomic_load_explicit(&s_queue_shutdown_requested,memory_order_acquire)&&
            jq_mailbox_offer(&s_worker_mailbox[worker][JQ_MAILBOX_HEADER_SLOT],t))return;
        /* Joined-worker shutdown drains every mailbox, including headers. */
    }
    if (!(retired & JQ_RETIRE_RECYCLED)) free(t);
}
static void jq_free_task(JqTask* t) { jq_free_task_worker(t, JQ_WORKER_MAX); }
static void jq_release_recycled_locked(void)
{
    for (unsigned w = 0; w < JQ_WORKER_MAX; ++w)
        for (unsigned c = 0; c < JQ_MAILBOX_CLASSES; ++c)
            free(atomic_exchange_explicit(&s_worker_mailbox[w][c], NULL, memory_order_acq_rel));
    for (unsigned c = 0; c < JQ_ALLOC_CLASSES; ++c) {
        while (s_alloc_free[c]) {
            JqTask* t = s_alloc_free[c];
            s_alloc_free[c] = t->next;
            free(t);
        }
        s_alloc_count[c] = 0;
    }
}
static int jq_shared_fingerprint_enabled(void)
{
    static atomic_int cached = ATOMIC_VAR_INIT(-1);
    int value = atomic_load_explicit(&cached, memory_order_acquire);
    if (value < 0) {
        const char* e = ps3_opt_env("SPURS_JQ_SHARED_FINGERPRINT");
        value = e && !strcmp(e, "1");
        atomic_store_explicit(&cached, value, memory_order_release);
    }
    return value;
}

static s32 jq_execute(JqTask* t)
{
    /* The generated SPU code gets a fresh local store. Descriptor/binary reads
     * performed by the runner are from immutable copies; DMA payload EAs remain
     * guest-owned and must remain valid until completion. */
    const uint64_t ft0 = PS3_FT_ON() ? ps3_ft_now() : 0;
    const int dispatched = t->image && jq_shared_fingerprint_enabled()
        ? spu_workload_dispatch_job_snapshot_shared(t->binary, t->binary_size,
                                               t->job_ea, t->descriptor_size,
                                               t->descriptor, &t->image->fingerprint)
        : spu_workload_dispatch_job_snapshot(t->binary, t->binary_size,
                                               t->job_ea, t->descriptor_size,
                                               t->descriptor);
    s32 rc = dispatched ? CELL_OK : (s32)CELL_SPURS_JQ_ERROR_JOB_NOT_FOUND;
    if (ft0) ps3_ft_span(PS3_FT_JQ_EXEC, ps3_ft_host_tid(), t->queue_slot,
                         t->id, ft0, ps3_ft_now());
    return rc;
}
static int jq_task_runnable(const JqTask* task)
{
    const JqState* q = &s_queues[task->queue_slot];
    /* A barrier waits for every earlier pending job. An ordinary job waits
     * only for earlier barriers. The ordered heads are sufficient for both
     * predicates; arbitrary completion order does not change their meaning.
     * Sequence numbers are assigned monotonically under the pool lock. */
    if (task->flags & JQ_BARRIER_FLAGS)
        return !q->pending_head || q->pending_head->sequence >= task->sequence;
    return !q->barrier_head || q->barrier_head->sequence >= task->sequence;
}
#include "jq_dispatch_heads.h"
#include "jq_dependency_prefix.h"
#include "jq_prefix_cache.h"
static JqDispatchHeads s_dispatch_heads;
static JqPrefixCache s_jq_prefix_cache;
static int jq_prefix_cache_enabled(void)
{
    static int mode=-1;
    if(mode<0){const char* e=ps3_opt_env("SPURS_JQ_PREFIX_CACHE");mode=e&&!strcmp(e,"1");}
    return mode;
}
static void jq_waiter_changed(unsigned slot)
{
    jq_prefix_cache_invalidate(&s_jq_prefix_cache,slot);
#ifdef _WIN32
    jq_host_boost_refresh(slot);
#endif
}

/* All callers hold the pool lock. Launch-time choice is immutable so
 * tasks can never be split between the two dispatch representations. */
static int jq_heads_enabled(void)
{
    static int cached = -1;
    if (cached < 0) {
        cached = jq_scheduler_option("SPURS_JQ_DISPATCH_HEADS");
    }
    return cached;
}

static int jq_ready_enabled(void)
{
    static int mode=-1;
    if(mode<0)mode=jq_scheduler_option("SPURS_JQ_READY_HEADS");
    return mode && jq_heads_enabled();
}
static int jq_worker_wake_needed(void)
{
    static int mode=-1;
    if(mode<0){const char* e=ps3_opt_env("SPURS_JQ_READY_WAKE");mode=e&&!strcmp(e,"1");}
    if(!mode||s_pool_stopping)return 1;
    return jq_ready_wake_needed(mode,jq_ready_enabled(),s_dispatch_heads.ready,s_pool_stopping);
}
static void jq_ready_refresh_locked(unsigned q)
{
    if(jq_ready_enabled())jq_heads_refresh(&s_dispatch_heads,q);
}

static void jq_enqueue_locked(JqTask* t)
{
    ++s_waiting_tasks;
    if (jq_heads_enabled()) {
        jq_heads_enqueue(&s_dispatch_heads, t);
        jq_prefix_cache_invalidate(&s_jq_prefix_cache,t->queue_slot);
        jq_ready_refresh_locked(t->queue_slot);
    } else {
        t->next = NULL;
        if (s_task_tail) s_task_tail->next = t;
        else s_task_head = t;
        s_task_tail = t;
    }
}

/* Prefer a runnable head which directly satisfies a live waiter, or in
 * dependency-prefix mode leads to a queued target in the same list.
 * At least one oldest dispatch between preferred dispatches, including
 * under contention. Never infer cross-queue dependencies or skip barriers. */
static JqTask* jq_take_wait_preferred(void)
{
    static int mode=-1,prefix=-1;
    static unsigned prefer_next=1;
    if(mode<0){
        mode=jq_scheduler_option("SPURS_JQ_WAIT_PRIORITY");
        prefix=jq_scheduler_option("SPURS_JQ_DEPENDENCY_PREFIX");
    }
    if(!mode || !jq_targeted_wake_enabled())
        return jq_heads_take_ready(&s_dispatch_heads);
    uint32_t mask=0;
    if(prefer_next) {
        uint32_t candidates = s_dispatch_heads.ready & s_jq_waiter_slots;
        while (candidates) {
            const unsigned slot = (unsigned)__builtin_ctz(candidates);
            candidates &= candidates - 1u;
            JqTask* t=s_dispatch_heads.head[slot];
            if(!t || !jq_task_runnable(t))continue;
            const unsigned limit=prefix?JQ_DEPENDENCY_PREFIX_LIMIT:1u;
            const JqCompletionWaiter* w=s_jq_targeted_waiters[slot];
            const uint64_t generation=s_jq_queue_generation[slot];
            const int matches=jq_prefix_cache_enabled()
                ? jq_prefix_cache_match(&s_jq_prefix_cache,slot,t,w,generation,limit)
                : jq_prefix_scan(t,w,generation,limit);
            if(matches)mask|=1u<<slot;
        }
    }
    return jq_heads_take_preferred(&s_dispatch_heads,mask,&prefer_next);
}

static JqTask* jq_take_runnable(void)
{
    if (jq_heads_enabled()) {
        JqTask* t = jq_ready_enabled()?jq_take_wait_preferred():jq_heads_take(&s_dispatch_heads);
        if (t) {
            assert(s_waiting_tasks); --s_waiting_tasks;
            jq_prefix_cache_invalidate(&s_jq_prefix_cache,t->queue_slot);
        }
        return t;
    }
    JqTask* previous=NULL;
    for(JqTask* t=s_task_head;t;previous=t,t=t->next) {
        if(!jq_task_runnable(t)) continue;
        if(previous) previous->next=t->next; else s_task_head=t->next;
        if(s_task_tail==t) s_task_tail=previous;
        assert(s_waiting_tasks); --s_waiting_tasks;
        t->next=NULL;return t;
    }
    return NULL;
}
#ifdef _WIN32
static DWORD WINAPI jq_worker_main(LPVOID arg)
#else
static void* jq_worker_main(void* arg)
#endif
{
    u32 worker_no = (u32)(uintptr_t)arg;
#ifdef _WIN32
    { ULONG guard = 256u * 1024u; SetThreadStackGuarantee(&guard); }
#endif
    /* Serialize the one-time name helper's Windows API lookup at startup.
     * Keep the name stable across image dispatches for external profilers. */
    jq_lock();
    ps3_thread_name("spu jq %u",worker_no);
    jq_unlock();
    ps3_host_sched_apply("JQ",(int)worker_no);
    ps3_host_cpu_window cpu_window;
    ps3_host_cpu_window_init(&cpu_window,ps3_host_sample_every("SPURS_JQ_CPU_WINDOW_JOBS"));
    spurs_job_set_spu_num(worker_no);
    for (;;) {
        jq_lock();
        JqTask* t=NULL;
        while (((worker_no == 0 && s_jq_spu0_busy) || !(t=jq_take_runnable())) &&
               !s_pool_stopping) jq_await_worker(worker_no);
        if (!t) { jq_unlock(); break; }
        if (worker_no == 0) s_jq_spu0_busy = 1;
#ifdef _WIN32
        jq_host_boost_begin(worker_no,t);
        /* Baton-pass on a successful take: one enqueue/retirement may make
         * several jobs runnable, even if no new producer arrives. */
        if (jq_worker_wake_enabled() && s_waiting_tasks) jq_notify_workers();
#endif
        jq_unlock();
        s32 result = jq_execute(t);
        jq_lock();
#ifdef _WIN32
        jq_host_boost_end(worker_no);
#endif
        if (worker_no == 0) s_jq_spu0_busy = 0;
        jq_finish_locked(t, result);
        jq_unlock();
        jq_free_task_worker(t, worker_no);
        ps3_host_cpu_window_job(&cpu_window,"JQ",(int)worker_no);
    }
    if(cpu_window.every&&cpu_window.count)
        ps3_host_cpu_window_report(&cpu_window,"JQ",(int)worker_no);
    spu_workload_job_cache_thread_cleanup();
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}
/* Called with the lock. On thread creation failure, run synchronously instead
 * of losing a queued job; partially started workers remain available. */
static int jq_pool_start_locked(void)
{
    if (s_pool_workers) return 1;
    int requested = jq_requested_workers();
    if (!requested) return 0;
    s_pool_stopping = 0;
    for (int i = 0; i < requested; ++i) {
#ifdef _WIN32
        memset(&s_jq_boost[i],0,sizeof(s_jq_boost[i]));
        HANDLE h = CreateThread(NULL, 1u << 20, jq_worker_main,
                                (void*)(uintptr_t)i, 0, NULL);
        if (!h) break;
        s_jq_threads[i] = h;
#else
        if (pthread_create(&s_jq_threads[i], NULL, jq_worker_main,
                           (void*)(uintptr_t)i) != 0) break;
#endif
        s_pool_workers++;
    }
    if (!s_pool_workers) return 0;
    fprintf(stderr, "[spurs-jq] async pool: %d worker(s) (requested %d)\n",
            s_pool_workers, requested);
    return 1;
}
static void jq_wait_for_dispatches(void)
{
    jq_lock();
    while (atomic_load_explicit(&s_active_job_dispatches, memory_order_acquire))
        jq_await();
    jq_unlock();
}
/* PushSync snapshots the selected tags' submissions, so later pushes cannot
 * keep it waiting; a completed COUNT alone is incorrect with out-of-order
 * workers, so inspect the pending serials instead. */
static void jq_wait_for_tag_mask(u32 slot, u32 mask)
{
    if (slot >= CELL_SPURS_JQ_MAX_QUEUES || !mask) return;
    uint64_t target[32] = {0};
    const uint64_t lock0 = PS3_FT_ON() ? ps3_ft_now() : 0;
    jq_lock();
    const uint64_t ft0 = lock0 ? ps3_ft_now() : 0;
    if (ft0) ps3_ft_span(PS3_FT_JQ_SYNC_LOCK, ps3_ft_host_tid(), slot, mask, lock0, ft0);
    const uint32_t host_tid = ft0 ? ps3_ft_host_tid() : 0;
    if (!ft0) {
        /* Only currently pending tags can delay this snapshot. Later
         * admissions have larger serials and cannot extend the wait. */
        mask = jq_snapshot_pending(&s_queues[slot], mask, target);
    } else {
        /* Trace consumers need the submitted watermark, including tags
         * whose last submitted job already retired. Keep it unchanged. */
        for (u32 tag = 0; tag < 32; ++tag)
            if (mask & (1u << tag)) {
                target[tag] = atomic_load_explicit(&s_tag_submitted[slot][tag],
                                                     memory_order_acquire);
                if (target[tag]) {
                    const uint64_t now = ps3_ft_now();
                    ps3_ft_span(PS3_FT_JQ_TARGET, host_tid, slot * 32u + tag,
                                (u32)target[tag], now, now);
                }
            }
    }
    jq_wait_completion_locked(slot, mask, target, 0);
    if (ft0) ps3_ft_span(PS3_FT_JQ_SYNC, host_tid, slot, mask, ft0, ps3_ft_now());
    jq_unlock();
}
static void jq_wait_for_queue_dispatches(u32 slot)
{
    jq_wait_for_tag_mask(slot, UINT32_MAX);
}
static int jq_alloc(void)
{
    for (int i = 0; i < CELL_SPURS_JQ_MAX_QUEUES; i++) {
        if (!s_queues[i].in_use) return i;
    }
    return -1;
}

static int jq_find_handle(u32 handle_ea)
{
    for (int i = 0; i < CELL_SPURS_JQ_MAX_QUEUES; i++)
        if (s_queues[i].in_use && s_queues[i].handle_ea == handle_ea)
            return i;
    return -1;
}

static int jq_create_state(u32 handle_ea, u32 max_jobs)
{
    if (!vm_base || !handle_ea || handle_ea > UINT32_MAX - 4u)
        return -1;
    jq_lock();
    int slot = jq_find_handle(handle_ea);
    if (slot < 0) slot = jq_alloc();
    if (slot >= 0 && !s_queues[slot].in_use) {
        JqState* q = &s_queues[slot];
        jq_completion_generation_advance((u32)slot);
        memset(q, 0, sizeof(*q));
        q->in_use = q->accepting = 1;
        q->handle_ea = handle_ea;
        q->maxJobs = max_jobs ? max_jobs : CELL_SPURS_JQ_MAX_JOBS;
        q->nextJobId = 1;
        atomic_store_explicit(&s_queue_shutdown_requested, 0, memory_order_release);
        for (u32 tag = 0; tag < 32; ++tag) {
            atomic_store(&s_tag_submitted[slot][tag], 0);
            atomic_store(&s_tag_completed[slot][tag], 0);
        }
        if (PS3_FT_ON()) { const uint64_t now = ps3_ft_now();
            ps3_ft_span(PS3_FT_JQ_LIFETIME, (u32)slot, handle_ea, 1, now, now); }
    }
    jq_unlock();
    if (slot >= 0) vm_write32(handle_ea, (u32)slot);
    return slot;
}

static int jq_port_slot(u32 port_ea)
{
    if (!vm_base || !port_ea || port_ea > UINT32_MAX - 4u) return -1;
    jq_lock();
    int result = -1;
    const unsigned bucket = ((port_ea >> 7) ^ (port_ea >> 14) ^
                             (port_ea >> 21)) & 127u;
    int i = (int)s_port_hint[bucket] - 1;
    if (i < 0 || !s_ports[i].in_use || s_ports[i].port_ea != port_ea) {
        for (i = 0; i < CELL_SPURS_JQ_MAX_PORTS; ++i)
            if (s_ports[i].in_use && s_ports[i].port_ea == port_ea) break;
    }
    if (i < CELL_SPURS_JQ_MAX_PORTS) {
        s_port_hint[bucket] = (unsigned char)(i + 1);
        const u32 slot = s_ports[i].queue_slot;
        if (slot < CELL_SPURS_JQ_MAX_QUEUES && s_queues[slot].in_use)
            result = (int)slot;
    }
    jq_unlock();
    return result;
}
static s32 jq_register_port(u32 port_ea, u32 queue_slot)
{
    jq_lock();
    if (queue_slot >= CELL_SPURS_JQ_MAX_QUEUES || !s_queues[queue_slot].in_use) {
        jq_unlock();
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    }
    const u32 queue_ea = s_queues[queue_slot].handle_ea;
    int free_slot = -1;
    for (int i = 0; i < CELL_SPURS_JQ_MAX_PORTS; ++i) {
        if (s_ports[i].in_use && s_ports[i].port_ea == port_ea) {
            s_ports[i].queue_slot = queue_slot;
            free_slot = -2;
            break;
        }
        if (!s_ports[i].in_use && free_slot < 0) free_slot = i;
    }
    if (free_slot == -1) {
        jq_unlock();
        return (s32)CELL_SPURS_JQ_ERROR_OUT_OF_MEMORY;
    }
    if (free_slot >= 0) {
        s_ports[free_slot].in_use = 1;
        s_ports[free_slot].port_ea = port_ea;
        s_ports[free_slot].queue_slot = queue_slot;
    }
    jq_unlock();

    /* SDK Port2 layout: self EA at +0, atomic job counters at +0x10,
     * queue EA at +0x18, and the queue handle at +0x1C. */
    vm_write32(port_ea + 0x00, port_ea);
    vm_write32(port_ea + 0x10, 0);
    vm_write32(port_ea + 0x14, 0);
    vm_write32(port_ea + 0x18, queue_ea);
    vm_write32(port_ea + 0x1C, queue_slot);
    return CELL_OK;
}

/* API */

s32 cellSpursJobQueueAttributeInitialize(CellSpursJobQueueAttribute* attr)
{
    const u32 ea = (u32)(uintptr_t)attr;
    if (!vm_base || !ea || ea > UINT32_MAX - sizeof(*attr))
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;

    memset(vm_base + ea, 0, sizeof(*attr));
    vm_write32(ea + 0, 64);
    vm_write32(ea + 4, 1);
    /* Default priority: normal on all SPUs */
    for (int i = 0; i < 8; i++)
        vm_write8(ea + 8 + (u32)i, CELL_SPURS_JQ_PRIORITY_NORMAL);

    return CELL_OK;
}

s32 cellSpursJobQueueAttributeSetMaxGrab(CellSpursJobQueueAttribute* attr, u32 maxGrab)
{
    const u32 ea = (u32)(uintptr_t)attr;
    if (!vm_base || !ea || ea > UINT32_MAX - sizeof(*attr))
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    vm_write32(ea + 4, maxGrab);
    return CELL_OK;
}

/* This import's ABI is not documented in the local headers. Keep it as a
 * permissive success stub; no attribute fields are changed. */
u64 cellSpursJobQueueAttributeSetDoBusyWaiting(
    u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7)
{
    (void)a0; (void)a1; (void)a2; (void)a3;
    (void)a4; (void)a5; (void)a6; (void)a7;
    return (u64)(s64)(s32)CELL_OK;
}

/* SDK ABI: revision and internal-version arguments precede CellSpurs and the
 * queue handle, placing those pointers in the third and fourth saved slots.
 * This inline HLE registers queue state without an asynchronous pool. */
u64 _cellSpursCreateJobQueueWithJobDescriptorPool(
    u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7)
{
    (void)a0; (void)a1; (void)a4; (void)a5; (void)a6; (void)a7;
    const u32 spurs_ea = (u32)a2;
    const u32 jq_ea = (u32)a3;
    if (!vm_base || !spurs_ea || !jq_ea || jq_ea > UINT32_MAX - 4u)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;

    int slot = jq_create_state(jq_ea, CELL_SPURS_JQ_MAX_JOBS);
    if (slot < 0)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_OUT_OF_MEMORY;
    return CELL_OK;
}

s32 cellSpursCreateJobQueue(void* spurs, CellSpursJobQueue* jq,
                            const CellSpursJobQueueAttribute* attr,
                            void* buffer, u32 bufferSize)
{
    const u32 attr_ea = (u32)(uintptr_t)attr;
    const u32 jq_ea = (u32)(uintptr_t)jq;
    (void)spurs; (void)buffer; (void)bufferSize;
    printf("[cellSpursJq] CreateJobQueue()\n");

    if (!vm_base || !jq_ea || !attr_ea ||
        jq_ea > UINT32_MAX - 4u || attr_ea > UINT32_MAX - sizeof(*attr))
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;

    const u32 max_jobs = vm_read32(attr_ea + 0);
    if (!max_jobs || max_jobs > CELL_SPURS_JQ_MAX_JOBS)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;

    int slot = jq_create_state(jq_ea, max_jobs);
    if (slot < 0) return (s32)CELL_SPURS_JQ_ERROR_OUT_OF_MEMORY;
    return CELL_OK;
}

s32 cellSpursDestroyJobQueue(CellSpursJobQueue* jq)
{
    const u32 jq_ea = (u32)(uintptr_t)jq;
    if (!vm_base || !jq_ea || jq_ea > UINT32_MAX - 4u)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    u32 slot = vm_read32(jq_ea);
    if (slot >= CELL_SPURS_JQ_MAX_QUEUES)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_lock();
    JqState* q = &s_queues[slot];
    if (!q->in_use || q->handle_ea != jq_ea) {
        jq_unlock(); return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    }
    q->accepting = 0;
    jq_notify_producers(slot);
    while (q->jobCount) jq_await();
    q->in_use = 0;
    jq_completion_generation_advance(slot);
    if (PS3_FT_ON()) { const uint64_t now = ps3_ft_now();
        ps3_ft_span(PS3_FT_JQ_LIFETIME, slot, jq_ea, 0, now, now); }
    for (int i = 0; i < CELL_SPURS_JQ_MAX_PORTS; ++i)
        if (s_ports[i].in_use && s_ports[i].queue_slot == slot)
            s_ports[i].in_use = 0;
    jq_unlock();
    return CELL_OK;
}

/* Keep immutable descriptor/image preparation before admission to retain
 * validation, allocation and guest-read error precedence. Nonblocking copy
 * pushes can preflight before guest descriptor allocation. */
typedef struct {
    uint64_t full, busy, aborted, binary_bytes, descriptor_bytes, guest_copy_bytes;
} JqRejectProfile;
static JqRejectProfile s_jq_reject_profile;
static int s_jq_reject_profile_enabled = -1;

/* Pool lock held. No diagnostics on the accepted hot path. */
static void jq_note_rejected_locked(const JqTask* t, u32 flags, s32 rc)
{
    if (!(flags & JQ_FLAG_NON_BLOCKING)) return;
    if (s_jq_reject_profile_enabled < 0) {
        const char* e = getenv("SPURS_JQ_REJECT_PROFILE");
        s_jq_reject_profile_enabled = e && !strcmp(e, "1");
    }
    if (!s_jq_reject_profile_enabled) return;
    if (rc == (s32)CELL_SPURS_JQ_ERROR_QUEUE_FULL) ++s_jq_reject_profile.full;
    else if (rc == (s32)CELL_SPURS_JQ_ERROR_BUSY) ++s_jq_reject_profile.busy;
    else if (rc == (s32)CELL_SPURS_JQ_ERROR_ABORT) ++s_jq_reject_profile.aborted;
    else return;
    s_jq_reject_profile.binary_bytes += t->binary_size;
    s_jq_reject_profile.descriptor_bytes += 2u * (uint64_t)t->descriptor_size;
    if (t->owned_descriptor)
        s_jq_reject_profile.guest_copy_bytes += t->descriptor_size;
}

s32 cellSpursShutdownJobQueue(void)
{
    atomic_store_explicit(&s_queue_shutdown_requested, 1, memory_order_release);
    jq_wait_for_dispatches();
    jq_lock();
    s_pool_stopping = 1;
    jq_notify(CELL_SPURS_JQ_MAX_QUEUES);
    int n = s_pool_workers;
    jq_unlock();
    for (int i = 0; i < n; ++i) {
#ifdef _WIN32
        WaitForSingleObject(s_jq_threads[i], INFINITE);
        CloseHandle(s_jq_threads[i]);
        s_jq_threads[i] = NULL;
#else
        pthread_join(s_jq_threads[i], NULL);
#endif
    }
    jq_lock();
    s_pool_workers = 0;
    s_pool_stopping = 0;
    const int split_resources=jq_split_resources();
    if(split_resources)jq_resources_lock();
    jq_release_recycled_locked();
    if (jq_persist_images())
        for (unsigned i = 0; i < JQ_IMAGE_SLOTS; ++i)
            free(jq_directory_detach(s_jq_images, i));
    if(split_resources)jq_resources_unlock();
    const JqRejectProfile rejected = s_jq_reject_profile;
    const int report_rejected = s_jq_reject_profile_enabled == 1;
    memset(&s_jq_reject_profile, 0, sizeof(s_jq_reject_profile));
    jq_unlock();
    if (report_rejected)
        fprintf(stderr, "[JQ-REJECT] full=%llu busy=%llu abort=%llu binary=%llu descriptor=%llu guest-copy=%llu bytes\n",
            (unsigned long long)rejected.full, (unsigned long long)rejected.busy,
            (unsigned long long)rejected.aborted, (unsigned long long)rejected.binary_bytes,
            (unsigned long long)rejected.descriptor_bytes, (unsigned long long)rejected.guest_copy_bytes);
    return CELL_OK;
}

s32 cellSpursJoinJobQueue(void)
{
    jq_wait_for_dispatches();
    return CELL_OK;
}

/* Prepare immutable job header+image at submission time. DMA payload buffers
 * remain guest-owned and may be mutated by the title; hardware likewise
 * requires titles to synchronize those buffers with job execution. */
static JqTask* jq_prepare(u32 job_ea, u32 descriptor_size)
{
    if (!vm_base || !job_ea ||
        (descriptor_size != 128u && descriptor_size != 256u) ||
        job_ea > UINT32_MAX - descriptor_size) return NULL;
    uint8_t descriptor[256];
    /* Capture before decoding, exactly as before. Never defer guest reads
     * until the worker runs: the submitting thread may reuse the descriptor. */
    memcpy(descriptor, vm_base + job_ea, descriptor_size);
    const uint8_t* h = descriptor;
    u64 ea64 = 0;
    for (unsigned i = 0; i < 8; ++i) ea64 = (ea64 << 8) | h[i];
    ea64 &= ~1ull;
    const u32 binary_size = (((u32)h[8] << 8) | h[9]) << 4;
    if (ea64 > UINT32_MAX || ea64 == 0 || binary_size == 0 ||
        binary_size > 0x40000u || ea64 > UINT32_MAX - binary_size)
        return NULL;

    /* Keep private snapshots inline in the recyclable task allocation. Shared
     * snapshots use an exact-size header and a pinned immutable image. */
    const int share = jq_share_images();
    JqTask* t = jq_alloc_task(share ? 0u : binary_size);
    if (!t) return NULL;
    memset(t, 0, sizeof(*t));
    memcpy(t->descriptor, descriptor, descriptor_size);
    t->binary_size = binary_size;
    t->job_ea = job_ea;
    t->descriptor_size = descriptor_size;
    if (share) {
        t->image = jq_image_capture((u32)ea64, binary_size);
        if (!t->image) { free(t); return NULL; }
        t->binary = t->image->bytes;
    } else {
        t->binary = (const uint8_t*)(t + 1);
        memcpy((uint8_t*)t->binary, vm_base + (u32)ea64, binary_size);
    }
    return t;
}

static s32 jq_push_slot_mode_flags(u32 slot, u32 job_ea, u32 jobSize,
                             u32 tag, u32 id_ea, int copy_push, u32 flags)
{
    if (slot >= CELL_SPURS_JQ_MAX_QUEUES || tag >= 32u || (flags & ~7u))
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    static atomic_int order_trace = ATOMIC_VAR_INIT(-1);
    int trace = atomic_load_explicit(&order_trace, memory_order_acquire);
    if (trace < 0) {
        trace = getenv("SPURS_JQ_ORDER_TRACE") != NULL;
        atomic_store_explicit(&order_trace, trace, memory_order_release);
    }
    if(trace) {
        static atomic_uint records;
        if(atomic_fetch_add_explicit(&records,1,memory_order_relaxed)<32)
            fprintf(stderr,"[jq-order] queue=%u tag=%u flags=%u copy=%d job=%08X\n",slot,tag,flags,copy_push,job_ea);
    }
    const uint64_t prep0 = PS3_FT_ON() ? ps3_ft_now() : 0;
    JqTask* t = jq_prepare(job_ea, jobSize);
    if (prep0) ps3_ft_span(PS3_FT_JQ_PREP, ps3_ft_host_tid(), slot,
                            job_ea, prep0, ps3_ft_now());
    if (!t) return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    static atomic_int async_copy_enabled = ATOMIC_VAR_INIT(-1);
    int async_copy = atomic_load_explicit(&async_copy_enabled, memory_order_acquire);
    if (async_copy < 0) {
        const char* setting=getenv("SPURS_JQ_ASYNC_COPY");
        async_copy = !setting || setting[0]!='0';
        atomic_store_explicit(&async_copy_enabled, async_copy, memory_order_release);
    }
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
    if(copy_push && async_copy && (flags & JQ_FLAG_NON_BLOCKING)) {
        /* Linearize a provably rejected nonblocking attempt under the mutex.
         * All accepted attempts still use the original admission path. */
        jq_lock();
        JqState* pre=&s_queues[slot];
        s32 rejected=CELL_OK;
        if(pre->in_use && pre->accepting &&
           (pre->jobCount>=pre->maxJobs || pre->jobCount>=CELL_SPURS_JQ_MAX_JOBS))
            rejected=(s32)CELL_SPURS_JQ_ERROR_QUEUE_FULL;
        else if(pre->in_use && pre->accepting && pre->copy_sync_active)
            rejected=(s32)CELL_SPURS_JQ_ERROR_BUSY;
        /* With outstanding jobs, descriptor-allocation failure could force
         * a synchronous copy and yield BUSY before shutdown's ABORT.
         * Defer that ambiguous case to the original admission path. */
        else if(!pre->in_use || !pre->accepting ||
                (!pre->jobCount &&
                 atomic_load_explicit(&s_queue_shutdown_requested,memory_order_acquire)))
            rejected=(s32)CELL_SPURS_JQ_ERROR_ABORT;
        if(rejected!=CELL_OK) jq_note_rejected_locked(t,flags,rejected);
        jq_unlock();
        if(rejected!=CELL_OK) { jq_free_task(t); return rejected; }
    }
#endif
    if (copy_push && async_copy) {
        const uint64_t alloc0 = PS3_FT_ON() ? ps3_ft_now() : 0;
        u32 copied_ea = 0;
        const int recycle = jq_descriptor_recycle_enabled();
        const int32_t result = recycle
            ? ps3_guest_memory_alloc_descriptor(t->descriptor, jobSize, &copied_ea, &t->descriptor_slot_hint)
            : ps3_guest_memory_alloc(jobSize, 128u, &copied_ea);
        if (result == 0 && copied_ea) {
            t->owned_descriptor = copied_ea;
            if (!recycle) memcpy(vm_base + copied_ea, t->descriptor, jobSize);
            t->job_ea = copied_ea;
        }
        if (alloc0) ps3_ft_span(PS3_FT_JQ_DESC_ALLOC, ps3_ft_host_tid(), slot,
                               job_ea, alloc0, ps3_ft_now());
    }
    const int synchronous_copy = copy_push && !t->owned_descriptor;
    const uint64_t capacity0 = PS3_FT_ON() ? ps3_ft_now() : 0;
    jq_lock();
    JqState* q = &s_queues[slot];
    /* A copied descriptor has an owned guest EA, so ordinary SPU DMA sees
     * the snapshot after the submitter reuses its input. Allocation failure
     * retains the synchronous lifetime guarantee. */
    while (q->in_use && q->accepting &&
           (q->copy_sync_active || (synchronous_copy && q->jobCount) ||
            q->jobCount>=q->maxJobs || q->jobCount>=CELL_SPURS_JQ_MAX_JOBS)) {
        if(flags & JQ_FLAG_NON_BLOCKING) {
            const s32 result = q->jobCount>=q->maxJobs || q->jobCount>=CELL_SPURS_JQ_MAX_JOBS
                ? (s32)CELL_SPURS_JQ_ERROR_QUEUE_FULL : (s32)CELL_SPURS_JQ_ERROR_BUSY;
            jq_note_rejected_locked(t, flags, result);
            jq_unlock();jq_free_task(t);return result;
        }
        jq_await_producer(slot);
    }
    if (!q->in_use || !q->accepting ||
        atomic_load_explicit(&s_queue_shutdown_requested, memory_order_acquire)) {
        jq_note_rejected_locked(t, flags, (s32)CELL_SPURS_JQ_ERROR_ABORT);
        jq_unlock(); jq_free_task(t); return (s32)CELL_SPURS_JQ_ERROR_ABORT;
    }
    if (q->jobCount >= q->maxJobs || q->jobCount >= CELL_SPURS_JQ_MAX_JOBS) {
        jq_note_rejected_locked(t, flags, (s32)CELL_SPURS_JQ_ERROR_QUEUE_FULL);
        jq_unlock(); jq_free_task(t); return (s32)CELL_SPURS_JQ_ERROR_QUEUE_FULL;
    }
    if (capacity0) ps3_ft_span(PS3_FT_JQ_CAPACITY, ps3_ft_host_tid(), slot,
                                job_ea, capacity0, ps3_ft_now());
    if (synchronous_copy) q->copy_sync_active = 1;
    t->queue_slot = slot;
    t->flags=flags;
    t->sequence=++s_task_sequence;
    t->tag = tag;
    t->id = q->nextJobId++;
    if (q->nextJobId == 0) q->nextJobId = 1;
    t->tag_serial = atomic_fetch_add_explicit(&s_tag_submitted[slot][tag], 1,
                                               memory_order_acq_rel) + 1u;
    jq_pending_insert(q, t);
    if (PS3_FT_ON()) {
        const uint64_t now = ps3_ft_now();
        ps3_ft_span(PS3_FT_JQ_ADMIT, slot, t->id, tag, now, now);
        ps3_ft_span(PS3_FT_JQ_SERIAL, slot, t->id, (u32)t->tag_serial, now, now);
        ps3_ft_span(PS3_FT_JQ_FLAGS, slot, t->id, t->flags, now, now);
    }
    q->submitCount++;
    atomic_fetch_add_explicit(&s_active_job_dispatches, 1, memory_order_acq_rel);
    if (id_ea) vm_write32(id_ea, t->id);
    int asynchronous = !synchronous_copy && jq_pool_start_locked();
    if (asynchronous) {
        jq_enqueue_locked(t);
        /* Only workers gain runnable work on enqueue. Completion and
         * capacity predicates cannot become true until a job finishes. */
        if (!jq_selective_wake() || jq_task_runnable(t)) jq_notify_workers();
        jq_unlock();
        return CELL_OK;
    }
    if (!synchronous_copy) {
        q->copy_sync_active=1;
        while (!jq_task_runnable(t)) jq_await();
    }
    while (s_jq_spu0_busy) jq_await();
    s_jq_spu0_busy = 1;
    jq_unlock();
    /* SPURS_JQ_WORKERS=0 retains synchronous execution. */
    spurs_job_set_spu_num(0);
    s32 result = jq_execute(t);
    jq_lock();
    s_jq_spu0_busy = 0;
    jq_finish_locked(t, result);
    q->copy_sync_active = 0; jq_notify_producers(slot);
    jq_unlock();
    jq_free_task(t);
    return result;
}

static s32 jq_push_slot_mode(u32 slot,u32 job_ea,u32 jobSize,u32 tag,u32 id_ea,int copy_push)
{
    return jq_push_slot_mode_flags(slot,job_ea,jobSize,tag,id_ea,copy_push,JQ_FLAG_NON_BLOCKING);
}

static s32 jq_push_slot(u32 slot, u32 job_ea, u32 jobSize,
                        u32 tag, u32 id_ea)
{
    return jq_push_slot_mode(slot, job_ea, jobSize, tag, id_ea, 0);
}

s32 cellSpursJobQueuePush(CellSpursJobQueue* jq, const void* job,
                          u32 jobSize, u32 tag, CellSpursJobId* id)
{
    const u32 jq_ea = (u32)(uintptr_t)jq;
    const u32 id_ea = (u32)(uintptr_t)id;
    if (!vm_base || !jq_ea || jq_ea > UINT32_MAX - 4u)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    return jq_push_slot(vm_read32(jq_ea), (u32)(uintptr_t)job,
                        jobSize, tag, id_ea);
}

s32 cellSpursJobQueuePushJob(CellSpursJobQueue* jq, const CellSpursJob256* job,
                             u32 tag, CellSpursJobId* id)
{
    return cellSpursJobQueuePush(jq, job, 256, tag, id);
}

s32 cellSpursJobQueuePort2Create(CellSpursJobQueuePort* port, CellSpursJobQueue* jq)
{
    const u32 port_ea = (u32)(uintptr_t)port;
    const u32 jq_ea = (u32)(uintptr_t)jq;
    if (!vm_base || !jq_ea || !port_ea || jq_ea > UINT32_MAX - 4u ||
        port_ea > UINT32_MAX - CELL_SPURS_JQ_PORT2_SIZE) {
        jq_trace_port2("create", port_ea, jq_ea, 0, 0, 0, 0, -1,
                       (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT);
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    }
    if (port_ea & (CELL_SPURS_JQ_PORT2_ALIGN - 1u)) {
        jq_trace_port2("create", port_ea, jq_ea, 0, 0, 0, 0, -1,
                       (s32)CELL_SPURS_JQ_ERROR_ALIGN);
        return (s32)CELL_SPURS_JQ_ERROR_ALIGN;
    }

    /* Port creation may be the first HLE entry reached for a guest queue. */
    int slot = jq_create_state(jq_ea, CELL_SPURS_JQ_MAX_JOBS);
    if (slot < 0) {
        jq_trace_port2("create", port_ea, jq_ea, 0, 0, 0, 0, slot,
                       (s32)CELL_SPURS_JQ_ERROR_OUT_OF_MEMORY);
        return (s32)CELL_SPURS_JQ_ERROR_OUT_OF_MEMORY;
    }
    s32 rc = jq_register_port(port_ea, (u32)slot);
    jq_trace_port2("create", port_ea, jq_ea, 0, 0, 0, 0, slot, rc);
    return rc;
}

s32 cellSpursJobQueuePort2Destroy(CellSpursJobQueuePort* port)
{
    const u32 port_ea = (u32)(uintptr_t)port;
    if (!vm_base || !port_ea || port_ea > UINT32_MAX - CELL_SPURS_JQ_PORT2_SIZE)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    if (port_ea & (CELL_SPURS_JQ_PORT2_ALIGN - 1u))
        return (s32)CELL_SPURS_JQ_ERROR_ALIGN;
    const int slot = jq_port_slot(port_ea);
    if (slot < 0)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_lock();
    for (int i = 0; i < CELL_SPURS_JQ_MAX_PORTS; i++)
        if (s_ports[i].in_use && s_ports[i].port_ea == port_ea)
            memset(&s_ports[i], 0, sizeof(s_ports[i]));
    jq_unlock();
    vm_write32(port_ea + 0x00, 0);
    vm_write32(port_ea + 0x18, 0);
    vm_write32(port_ea + 0x1C, 0);
    return CELL_OK;
}

u64 cellSpursJobQueuePort2PushSync(
    u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7)
{
    /* SDK ABI: port, job-tag mask, DMA tag, flags. The tag mask is a value,
     * not a guest pointer; only matching jobs on this port's queue are joined. */
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6; (void)a7;
    const u32 port_ea = (u32)a0;
    if (!vm_base || !port_ea || port_ea > UINT32_MAX - 4u)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    const int slot = jq_port_slot(port_ea);
    if (slot < 0)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_NOT_INITIALIZED;
    jq_wait_for_tag_mask((u32)slot, (u32)a1);
    return CELL_OK;
}

/* Flush joins all jobs submitted on this queue before the call. */
u64 cellSpursJobQueuePort2PushFlush(
    u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    (void)a5; (void)a6; (void)a7;
    const u32 port_ea = (u32)a0;
    if (!vm_base || !port_ea || port_ea > UINT32_MAX - 4u)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    const int slot = jq_port_slot(port_ea);
    if (slot < 0)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_NOT_INITIALIZED;
    jq_wait_for_queue_dispatches((u32)slot);
    return CELL_OK;
}

s32 cellSpursJobQueueSendSignal(CellSpursJobQueue* jq, CellSpursJobId id)
{
    const u32 ea = (u32)(uintptr_t)jq;
    if (!vm_base || !ea || ea > UINT32_MAX - 4u)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    const u32 slot = vm_read32(ea);
    if (slot >= CELL_SPURS_JQ_MAX_QUEUES) return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_lock();
    s32 result = s_queues[slot].in_use ? jq_status_for_id(&s_queues[slot], id)
                                        : (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_unlock();
    return result;
}

s32 cellSpursJobQueueWait(CellSpursJobQueue* jq, CellSpursJobId id)
{
    const u32 ea = (u32)(uintptr_t)jq;
    if (!vm_base || !ea || ea > UINT32_MAX - 4u || id == 0)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    const u32 slot = vm_read32(ea);
    if (slot >= CELL_SPURS_JQ_MAX_QUEUES)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_lock();
    JqState* q = &s_queues[slot];
    if (!q->in_use) { jq_unlock(); return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT; }
    const int same_queue = jq_wait_completion_locked(slot, 0, NULL, id);
    s32 result = same_queue ? jq_status_for_id(q, id)
                            : (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_unlock();
    return result;
}

s32 cellSpursJobQueueTryWait(CellSpursJobQueue* jq, CellSpursJobId id)
{
    const u32 ea = (u32)(uintptr_t)jq;
    if (!vm_base || !ea || ea > UINT32_MAX - 4u || id == 0)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    const u32 slot = vm_read32(ea);
    if (slot >= CELL_SPURS_JQ_MAX_QUEUES)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_lock();
    JqState* q = &s_queues[slot];
    s32 result = !q->in_use ? (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT :
                 jq_pending_id(q, id) ? (s32)CELL_SPURS_JQ_ERROR_BUSY :
                 jq_status_for_id(q, id);
    if (result == (s32)CELL_SPURS_JQ_ERROR_JOB_NOT_FOUND && !q->submitCount)
        result = (s32)CELL_SPURS_JQ_ERROR_BUSY;
    jq_unlock();
    return result;
}

s32 cellSpursJobQueueGetCount(CellSpursJobQueue* jq, u32* count)
{
    const u32 ea = (u32)(uintptr_t)jq, ce = (u32)(uintptr_t)count;
    if (!vm_base || !ea || !ce || ea > UINT32_MAX - 4u || ce > UINT32_MAX - 4u)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    u32 slot = vm_read32(ea);
    if (slot >= CELL_SPURS_JQ_MAX_QUEUES)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_lock();
    if (!s_queues[slot].in_use) { jq_unlock(); return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT; }
    u32 n = s_queues[slot].jobCount;
    jq_unlock();
    vm_write32(ce, n);
    return CELL_OK;
}

s32 cellSpursJobQueueSemaphoreTryAcquire(CellSpursJobQueue* jq)
{
    const u32 ea = (u32)(uintptr_t)jq;
    if (!vm_base || !ea || ea > UINT32_MAX - 4u)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    u32 slot = vm_read32(ea);
    if (slot >= CELL_SPURS_JQ_MAX_QUEUES)
        return (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    jq_lock();
    s32 result = !s_queues[slot].in_use ? (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT :
                 s_queues[slot].jobCount ? (s32)CELL_SPURS_JQ_ERROR_BUSY : CELL_OK;
    jq_unlock();
    return result;
}

u64 cellSpursJobQueuePort2Sync(
    u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    (void)a5; (void)a6; (void)a7;
    const u32 port_ea = (u32)a0;
    if (!vm_base || !port_ea || port_ea > UINT32_MAX - 4u)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    const int slot = jq_port_slot(port_ea);
    if (slot < 0)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_NOT_INITIALIZED;
    jq_wait_for_queue_dispatches((u32)slot);
    return CELL_OK;
}

u64 _cellSpursJobQueuePort2CopyPushJobBody(
    u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7)
{
    (void)a6; (void)a7;
    const u32 port_ea = (u32)a0;
    const u32 job_ea = (u32)a1;
    const u32 descriptor_size = (u32)a2;
    const u32 descriptor_pool_size = (u32)a3;
    const u32 tag = (u32)a4;
    const int slot = jq_port_slot(port_ea);
    if (getenv("GFD_QUEUE_TRACE") && slot != 1 && slot != 2) {
        static atomic_uint seen;
        if (atomic_fetch_add_explicit(&seen, 1, memory_order_relaxed) < 12)
            fprintf(stderr, "[gfd-copy-push] port=%08X job=%08X size=%u slot=%d\n",
                    port_ea, job_ea, descriptor_size, slot);
        fprintf(stderr, "[gfd-copy-header] binary=%016llX size16=%04X\n",
                (unsigned long long)vm_read64(job_ea), vm_read16(job_ea + 8));
    }
    if (!vm_base || !port_ea || port_ea > UINT32_MAX - CELL_SPURS_JQ_PORT2_SIZE) {
        jq_trace_port2("copy-push", port_ea, 0, job_ea, descriptor_size,
                       descriptor_pool_size, tag, slot,
                       (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT);
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT;
    }
    if (port_ea & (CELL_SPURS_JQ_PORT2_ALIGN - 1u)) {
        jq_trace_port2("copy-push", port_ea, 0, job_ea, descriptor_size,
                       descriptor_pool_size, tag, slot,
                       (s32)CELL_SPURS_JQ_ERROR_ALIGN);
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_ALIGN;
    }
    if (slot < 0) {
        jq_trace_port2("copy-push", port_ea, 0, job_ea, descriptor_size,
                       descriptor_pool_size, tag, slot,
                       (s32)CELL_SPURS_JQ_ERROR_NOT_INITIALIZED);
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_NOT_INITIALIZED;
    }
    s32 rc = jq_push_slot_mode_flags((u32)slot, job_ea, descriptor_size,
                               tag, 0, 1, (u32)a5);
    jq_trace_port2("copy-push", port_ea, vm_read32(port_ea + 0x18), job_ea,
                   descriptor_size, descriptor_pool_size, tag, slot, rc);
    if (getenv("GFD_QUEUE_TRACE") && slot == 0)
        fprintf(stderr, "[gfd-copy-result] rc=%08X\n", (u32)rc);
    return (u64)(s64)rc;
}

u64 _cellSpursJobQueuePort2PushJobBody(
    u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7)
{
    (void)a5; (void)a6; (void)a7;
    const u32 port_ea = (u32)a0;
    const u32 job_ea = (u32)a1;
    const u32 descriptor_size = (u32)a2;
    const u32 tag = (u32)a3;
    const int slot = jq_port_slot(port_ea);
    if (slot < 0)
        return (u64)(s64)(s32)CELL_SPURS_JQ_ERROR_NOT_INITIALIZED;
    return (u64)(s64)jq_push_slot_mode_flags((u32)slot, job_ea, descriptor_size, tag, 0, 0, (u32)a4);
}
