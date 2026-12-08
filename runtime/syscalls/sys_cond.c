/* ps3recomp - Kernel condition variables.
 *
 * The kernel commits a waiter before releasing its guest mutex. A host CV
 * alone does not retain a signal delivered between syscall entry and parking.
 * Keep explicit wait records under a separate lock; signals never need the
 * guest mutex, and a later waiter cannot steal an earlier waiter's wakeup.
 */
#include "sys_cond.h"
#include "sys_ppu_thread.h"   /* ppu_thread_note_block */
#include "sys_timer.h"        /* lv2_usec_deadline: QPC deadline for timed waits */
#include "../memory/vm.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "ps3emu/ps3_env_once.h"

struct sys_cond_waiter {
    struct sys_cond_waiter* next;
    int signalled;
    uint64_t tid;
#ifdef _WIN32
    CONDITION_VARIABLE cv;
#else
    pthread_cond_t cv;
#endif
};

sys_cond_info g_sys_conds[SYS_COND_MAX];
uint32_t g_cond_id_addr[SYS_COND_MAX + 1];

#ifdef _WIN32
static SRWLOCK s_table_lock = SRWLOCK_INIT;
static void table_lock(void) { AcquireSRWLockExclusive(&s_table_lock); }
static void table_unlock(void) { ReleaseSRWLockExclusive(&s_table_lock); }
static void cond_lock(sys_cond_info* c) { EnterCriticalSection(&c->signal_lock); }
static void cond_unlock(sys_cond_info* c) { LeaveCriticalSection(&c->signal_lock); }
static void cond_wake(struct sys_cond_waiter* w) { WakeConditionVariable(&w->cv); }
static void guest_lock(sys_mutex_info* m) { EnterCriticalSection(&m->cs); }
static void guest_unlock(sys_mutex_info* m) { LeaveCriticalSection(&m->cs); }

/* Milliseconds left to a lv2_usec_deadline() deadline, rounded UP (a timed wait
 * must not return before the guest's timeout); 0 once it has passed. */
static DWORD cond_ms_until(int64_t deadline)
{
    LARGE_INTEGER f, now;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    if (now.QuadPart >= deadline) return 0;
    const uint64_t left = (uint64_t)(deadline - now.QuadPart), q = (uint64_t)f.QuadPart;
    const uint64_t ms = (left / q) * 1000ull + ((left % q) * 1000ull + q - 1) / q;
    return ms >= (uint64_t)INFINITE ? (DWORD)(INFINITE - 1) : (DWORD)ms;
}
#else
static pthread_mutex_t s_table_lock = PTHREAD_MUTEX_INITIALIZER;
static void table_lock(void) { pthread_mutex_lock(&s_table_lock); }
static void table_unlock(void) { pthread_mutex_unlock(&s_table_lock); }
static void cond_lock(sys_cond_info* c) { pthread_mutex_lock(&c->signal_lock); }
static void cond_unlock(sys_cond_info* c) { pthread_mutex_unlock(&c->signal_lock); }
static void cond_wake(struct sys_cond_waiter* w) { pthread_cond_signal(&w->cv); }
static void guest_lock(sys_mutex_info* m) { pthread_mutex_lock(&m->mtx); }
static void guest_unlock(sys_mutex_info* m) { pthread_mutex_unlock(&m->mtx); }
#endif

/* Lock ordering is table -> condition. No caller holds the condition lock
 * while acquiring a guest mutex. Native locks survive slot recycling. */
static sys_cond_info* acquire_cond(uint32_t id)
{
    if (!id || id > SYS_COND_MAX) return NULL;
    table_lock();
    sys_cond_info* c = &g_sys_conds[id - 1];
    if (!c->active) { table_unlock(); return NULL; }
    cond_lock(c);
    table_unlock();
    return c;
}

int64_t sys_cond_create(ppu_context* ctx)
{
    uint32_t out = LV2_ARG_PTR(ctx, 0);
    uint32_t mid = LV2_ARG_U32(ctx, 1);
    uint32_t attr = LV2_ARG_PTR(ctx, 2);
    sys_mutex_info* m = sys_mutex_pin(mid);
    if (!m) return (int32_t)CELL_ESRCH;
    table_lock();
    for (unsigned i = 0; i < SYS_COND_MAX; ++i) {
        sys_cond_info* c = &g_sys_conds[i];
        if (c->active) continue;
        if (!c->initialized) {
#ifdef _WIN32
            if (!InitializeCriticalSectionEx(&c->signal_lock, 0, 0)) {
                table_unlock(); sys_mutex_unpin(m); return (int32_t)CELL_EAGAIN;
            }
#else
            int rc = pthread_mutex_init(&c->signal_lock, NULL);
            if (rc) { table_unlock(); sys_mutex_unpin(m); return (int32_t)CELL_EAGAIN; }
#endif
            c->initialized = 1;
        }
        c->mutex_id = mid;
        c->mutex = m;
        c->waiters = NULL;
        memset(c->name, 0, sizeof(c->name));
        /* sys_cond_attribute_t: pshared, flags, ipc_key u64 @0x08, name[8]
         * @0x10. Offset 8 copied the ipc_key into the log name. */
        if (attr) memcpy(c->name, (uint8_t*)vm_to_host(attr) + 0x10, 8);
        c->active = 1;
        g_cond_id_addr[i + 1] = out;
        if (out) {
            uint8_t* p = vm_to_host(out);
            uint32_t id = i + 1;
            p[0] = (uint8_t)(id >> 24); p[1] = (uint8_t)(id >> 16);
            p[2] = (uint8_t)(id >> 8); p[3] = (uint8_t)id;
        }
        if (getenv("PS3_SYNCLOG") || getenv("YDKJ_SYNCLOG")) {
            char name[9]; memcpy(name, c->name, 8); name[8] = 0;
            fprintf(stderr, "[SYNC] cond_create id=%u name='%s' mutex=%u id_at=0x%08X lr=0x%08X\n",
                    i + 1, name, mid, out, (uint32_t)ctx->lr);
        }
        table_unlock();
        return CELL_OK;
    }
    table_unlock();
    sys_mutex_unpin(m);
    return (int32_t)CELL_EAGAIN;
}

int64_t sys_cond_destroy(ppu_context* ctx)
{
    uint32_t id = LV2_ARG_U32(ctx, 0);
    if (!id || id > SYS_COND_MAX) return (int32_t)CELL_ESRCH;
    table_lock();
    sys_cond_info* c = &g_sys_conds[id - 1];
    if (!c->active) { table_unlock(); return (int32_t)CELL_ESRCH; }
    cond_lock(c);
    int32_t result = CELL_OK;
    if (c->waiters) result = (int32_t)CELL_EBUSY;
    else { c->active = 0; g_cond_id_addr[id] = 0; sys_mutex_unpin(c->mutex); c->mutex = NULL; }
    cond_unlock(c);
    table_unlock();
    return result;
}

int64_t sys_cond_wait(ppu_context* ctx)
{
    ppu_thread_note_block(ctx->thread_id);   /* PS3_PRIO_START */
    uint64_t timeout = LV2_ARG_U64(ctx, 1);
    /* Preserve upstream's opt-in wait diagnostics across the waiter rewrite. */
    const char* peek = ps3_env_once("PS3_COND_PEEK");
    if (peek) {
        uint32_t ea = (uint32_t)strtoul(peek, NULL, 16);
        if (ea) {
            const uint8_t* p = vm_to_host(ea);
            uint32_t value = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                             ((uint32_t)p[2] << 8) | p[3];
            fprintf(stderr, "[PEEK] [0x%08X]=%u (0x%08X) at cond_wait(cond=%u)\n",
                    ea, value, value, LV2_ARG_U32(ctx, 0));
        }
    }
#ifdef _WIN32
    const char* spurious = ps3_env_once("PS3_COND_SPURIOUS_MS");
    long probe_ms = spurious ? atol(spurious) : 0;
    if (probe_ms > 0 && !timeout) timeout = (uint64_t)probe_ms * 1000;
#endif
    if (timeout > ((1ull << 48) - 1)) timeout = (1ull << 48) - 1;
#ifdef _WIN32
    /* The QPC deadline below multiplies by the counter frequency in 64 bits;
     * past 2^40 us (12.7 days) that wraps, and nobody waits that long and
     * returns: treat it as infinite. */
    if (timeout > (1ull << 40)) timeout = 0;
#endif
    sys_cond_info* c = acquire_cond(LV2_ARG_U32(ctx, 0));
    if (!c) return (int32_t)CELL_ESRCH;
    sys_mutex_info* m = c->mutex;
    const sys_mutex_ownership ownership = sys_mutex_snapshot(m);
    if (ownership.tid != ctx->thread_id || ownership.depth <= 0) {
        cond_unlock(c); return (int32_t)CELL_EPERM;
    }
    struct sys_cond_waiter waiter = {0};
    waiter.tid = ctx->thread_id;
#ifdef _WIN32
    InitializeConditionVariable(&waiter.cv);
#else
    if (pthread_cond_init(&waiter.cv, NULL)) { cond_unlock(c); return (int32_t)CELL_EAGAIN; }
#endif
    struct sys_cond_waiter** tail = &c->waiters;
    while (*tail) tail = &(*tail)->next;
    *tail = &waiter;
    int depth = ownership.depth;
    sys_mutex_publish_owner(m, 0, 0);
    for (int i = 0; i < depth; ++i) guest_unlock(m);
#ifdef _WIN32
    sys_mutex_notify_unlocked(m);
#endif

    int32_t result = CELL_OK;
#ifdef _WIN32
    /* The timeout runs on the QPC. GetTickCount64 advances in system-timer
     * ticks (up to 15.6 ms), so measuring a 1 ms timeout with it came back up
     * to a tick late. The slice handed to the condition variable is rounded up
     * to whole milliseconds, so a wait never ends before the guest's timeout. */
    const int64_t deadline = timeout ? lv2_usec_deadline(timeout) : 0;
    while (!waiter.signalled) {
        DWORD ms = INFINITE;
        if (timeout) {
            ms = cond_ms_until(deadline);
            if (ms == 0) { result = (int32_t)CELL_ETIMEDOUT; break; }
        }
        BOOL ok = SleepConditionVariableCS(&waiter.cv, &c->signal_lock, ms);
        if (!ok && GetLastError() != ERROR_TIMEOUT && !waiter.signalled) {
            result = (int32_t)CELL_EFAULT; break;
        }
    }
#else
    struct timespec deadline;
    if (timeout) {
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += (time_t)(timeout / 1000000);
        deadline.tv_nsec += (long)((timeout % 1000000) * 1000);
        if (deadline.tv_nsec >= 1000000000L) {
            deadline.tv_sec++; deadline.tv_nsec -= 1000000000L;
        }
    }
    while (!waiter.signalled) {
        int rc = timeout ? pthread_cond_timedwait(&waiter.cv, &c->signal_lock, &deadline)
                         : pthread_cond_wait(&waiter.cv, &c->signal_lock);
        if (rc && !waiter.signalled) {
            result = (int32_t)(rc == ETIMEDOUT ? CELL_ETIMEDOUT : CELL_EFAULT);
            break;
        }
    }
#endif
    /* Keep this record (and the associated mutex pin) until reacquisition
     * completes. A timed-out record must not consume a later signal. */
    waiter.signalled = 1;
    cond_unlock(c);
    __atomic_add_fetch(&m->waiters, 1, __ATOMIC_SEQ_CST);
    for (int i = 0; i < depth; ++i) guest_lock(m);
    sys_mutex_publish_owner(m, ctx->thread_id, depth);
    __atomic_sub_fetch(&m->waiters, 1, __ATOMIC_SEQ_CST);
    cond_lock(c);
    struct sys_cond_waiter** link = &c->waiters;
    while (*link != &waiter) link = &(*link)->next;
    *link = waiter.next;
    cond_unlock(c);
#ifndef _WIN32
    pthread_cond_destroy(&waiter.cv);
#endif
    return result;
}

static int64_t signal_cond(uint32_t id, int all, int targeted, uint64_t tid)
{
    sys_cond_info* c = acquire_cond(id);
    if (!c) return (int32_t)CELL_ESRCH;
    struct sys_cond_waiter* chosen = NULL;
    int32_t best_priority = INT32_MAX;
    const int prioritized = !targeted && !all &&
        (c->mutex->protocol == SYS_SYNC_PRIORITY || c->mutex->protocol == SYS_SYNC_PRIORITY_INHERIT);
    for (struct sys_cond_waiter* w = c->waiters; w; w = w->next) {
        if (w->signalled || (targeted && w->tid != tid)) continue;
        if (all) { w->signalled = 1; cond_wake(w); continue; }
        if (!prioritized) { chosen = w; break; }
        int32_t priority = ppu_thread_priority_snapshot(w->tid);
        if (!chosen || priority < best_priority) { chosen = w; best_priority = priority; }
    }
    if (chosen) { chosen->signalled = 1; cond_wake(chosen); }
    cond_unlock(c);
    // The condition itself was valid. Distinguish an absent thread from
    // a live thread that is not waiting (RPCS3 sys_cond_signal_to contract).
    if (targeted && !chosen) return ppu_thread_exists(tid) ? (int32_t)CELL_EPERM : (int32_t)CELL_ESRCH;
    return CELL_OK;
}

int64_t sys_cond_signal(ppu_context* ctx) { return signal_cond(LV2_ARG_U32(ctx, 0), 0, 0, 0); }
int64_t sys_cond_signal_all(ppu_context* ctx) { return signal_cond(LV2_ARG_U32(ctx, 0), 1, 0, 0); }
int64_t sys_cond_signal_to(ppu_context* ctx) { return signal_cond(LV2_ARG_U32(ctx, 0), 0, 1, LV2_ARG_U64(ctx, 1)); }

#ifdef PS3RECOMP_COND_TEST
/* Inject spurious host wakes, without changing the guest-selected predicate. */
void sys_cond_test_spurious(uint32_t id)
{
    sys_cond_info* c = acquire_cond(id);
    if (!c) return;
    for (struct sys_cond_waiter* w = c->waiters; w; w = w->next) cond_wake(w);
    cond_unlock(c);
}
#endif

void sys_cond_init(lv2_syscall_table* tbl)
{
    /* Static storage starts empty. Registration must not memset live locks. */
    lv2_syscall_register(tbl, SYS_COND_CREATE, sys_cond_create);
    lv2_syscall_register(tbl, SYS_COND_DESTROY, sys_cond_destroy);
    lv2_syscall_register(tbl, SYS_COND_WAIT, sys_cond_wait);
    lv2_syscall_register(tbl, SYS_COND_SIGNAL, sys_cond_signal);
    lv2_syscall_register(tbl, SYS_COND_SIGNAL_ALL, sys_cond_signal_all);
    lv2_syscall_register(tbl, SYS_COND_SIGNAL_TO, sys_cond_signal_to);
}
