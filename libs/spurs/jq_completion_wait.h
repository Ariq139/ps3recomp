#ifndef PS3RECOMP_JQ_COMPLETION_WAIT_H
#define PS3RECOMP_JQ_COMPLETION_WAIT_H

#include <stdint.h>
#include <stdlib.h>
#include "jq_scheduler_policy.h"
#include <string.h>
#include <assert.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

/* Included after the pool lock, jq_await(), and jq_completion_pending().
 * Registration, predicate checks, signalling, and unlinking all use that
 * SAME lock. No waiter or condition address survives its owning stack frame.
 * Keep the lists outside JqState, whose storage is zeroed on slot reuse. */
typedef struct JqCompletionWaiter {
    struct JqCompletionWaiter* next;
    const uint64_t* target;
    uint64_t generation;
    uint32_t mask, id;
#ifdef _WIN32
    CONDITION_VARIABLE cond;
#else
    pthread_cond_t cond;
#endif
} JqCompletionWaiter;

static JqCompletionWaiter* s_jq_targeted_waiters[CELL_SPURS_JQ_MAX_QUEUES];
static uint64_t s_jq_queue_generation[CELL_SPURS_JQ_MAX_QUEUES];
/* Queue presence only: stale generations still need unlinking. All updates
 * share the scheduler lock and actual waiter matching remains authoritative. */
static uint32_t s_jq_waiter_slots;
#ifndef JQ_WAITER_CHANGED
#define JQ_WAITER_CHANGED(slot) ((void)(slot))
#endif

static int jq_targeted_wake_enabled(void)
{
    static int cached = -1;
    if (cached < 0) {
        cached = jq_scheduler_option("SPURS_JQ_TARGETED_WAKE");
    }
    return cached;
}

static void jq_signal_completion_waiter(JqCompletionWaiter* w)
{
#ifdef _WIN32
    WakeConditionVariable(&w->cond);
#else
    pthread_cond_signal(&w->cond);
#endif
}

/* A completed job can only change predicates for its own slot and id/tag.
 * Check the authoritative pending state AFTER removal, not completed counts.
 * Later submissions and out-of-order retirement must not extend/shorten a
 * captured tag snapshot. No arbitrary wake-one on a shared worker CV. */
static unsigned jq_notify_targeted(uint32_t slot, uint32_t id, uint32_t tag,
                                   uint64_t serial)
{
    unsigned signals = 0;
    for (JqCompletionWaiter* w = s_jq_targeted_waiters[slot]; w; w = w->next) {
        if (w->generation != s_jq_queue_generation[slot]) continue;
        if (w->id ? w->id != id :
            (!(w->mask & (1u << tag)) || serial > w->target[tag])) continue;
        if (!jq_completion_pending(slot, w->mask, w->target, w->id)) {
            jq_signal_completion_waiter(w);
            ++signals;
        }
    }
    return signals;
}

/* Slot destroy/recreate can occur before a signalled waiter reacquires the
 * lock. Wake that slot's old waiters and never let them follow a new queue. */
static void jq_completion_generation_advance(uint32_t slot)
{
    ++s_jq_queue_generation[slot];
    for (JqCompletionWaiter* w = s_jq_targeted_waiters[slot]; w; w = w->next)
        jq_signal_completion_waiter(w);
    JQ_WAITER_CHANGED(slot);
}

/* Returns 0 only if an opted-in wait outlives its queue generation. The
 * legacy/global path is unchanged when the experiment is disabled. */
static int jq_wait_completion_locked(uint32_t slot, uint32_t mask,
                                     const uint64_t* target, uint32_t id)
{
    if (!jq_targeted_wake_enabled()) {
        while (jq_completion_pending(slot, mask, target, id)) jq_await();
        return 1;
    }
    if (!jq_completion_pending(slot, mask, target, id)) return 1;
    const uint64_t generation = s_jq_queue_generation[slot];
    JqCompletionWaiter w;
    w.target = target; w.generation = generation; w.mask = mask; w.id = id;
#ifdef _WIN32
    InitializeConditionVariable(&w.cond);
    int usable = 1;
#else
    int usable = pthread_cond_init(&w.cond, NULL) == 0;
#endif
    if (usable) {
        w.next = s_jq_targeted_waiters[slot];
        s_jq_targeted_waiters[slot] = &w;
        s_jq_waiter_slots |= 1u << slot;
        JQ_WAITER_CHANGED(slot);
        while (generation == s_jq_queue_generation[slot] &&
               jq_completion_pending(slot, mask, target, id)) {
#ifdef _WIN32
            if (!SleepConditionVariableSRW(&w.cond, &s_jq_mutex, INFINITE, 0)) break;
#else
            if (pthread_cond_wait(&w.cond, &s_jq_mutex) != 0) break;
#endif
        }
        JqCompletionWaiter** link = &s_jq_targeted_waiters[slot];
        while (*link != &w) { assert(*link); link = &(*link)->next; }
        *link = w.next;
        if (!s_jq_targeted_waiters[slot]) s_jq_waiter_slots &= ~(1u << slot);
        JQ_WAITER_CHANGED(slot);
#ifndef _WIN32
        pthread_cond_destroy(&w.cond);
#endif
    }
    /* Initialization or wait failure falls back under the original lock.
     * No notification can slip between unlinking and the predicate check. */
    while (generation == s_jq_queue_generation[slot] &&
           jq_completion_pending(slot, mask, target, id)) jq_await();
    return generation == s_jq_queue_generation[slot];
}
#endif
