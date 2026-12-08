/*
 * ps3recomp - Kernel mutex syscalls
 *
 * Real mutex using host OS primitives.
 */

#ifndef SYS_MUTEX_H
#define SYS_MUTEX_H

#include "lv2_syscall_table.h"
#include "../ppu/ppu_context.h"
#include "../../include/ps3emu/ps3types.h"
#include "../../include/ps3emu/error_codes.h"

#include <stdint.h>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
#else
  #include <pthread.h>
  #include <time.h>
  #include <errno.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* lv2's pool is far larger than 256. Resistance: Fall of Man has 256
 * mutexes alive by its first intro movie (456 created, 200 destroyed),
 * so the next sys_mutex_create returned EAGAIN and the movie player
 * failed every start. 8192 keeps a wide margin at ~100 bytes a slot. */
#define SYS_MUTEX_MAX  8192

/* Protocol types */
#define SYS_SYNC_FIFO            0x1
#define SYS_SYNC_PRIORITY        0x2
#define SYS_SYNC_PRIORITY_INHERIT 0x3

/* Mutex flags */
#define SYS_SYNC_RECURSIVE       0x10
#define SYS_SYNC_NOT_RECURSIVE   0x20

/* PS3 mutex attribute struct (as seen in guest memory) */
typedef struct sys_mutex_attribute_t {
    uint32_t protocol;
    uint32_t recursive;
    uint32_t pshared;
    uint32_t adaptive;
    uint64_t key;
    int32_t  flags;
    uint32_t pad;
    char     name[8];
} sys_mutex_attribute_t;

/* Internal mutex descriptor */
typedef struct sys_mutex_info {
    int      active;
    char     name[8];
    uint32_t protocol;
    int      recursive;
    uint64_t owner_tid;   /* thread_id of current owner (for recursive/error checking) */
    int      lock_count;  /* recursive lock count */
    volatile int waiters; /* threads blocked acquiring it (sys_mutex_lock, cond re-lock) */
    unsigned owner_seq;   /* even when owner/depth snapshot is stable */

#ifdef _WIN32
    CRITICAL_SECTION cs;
    HANDLE           wait_handle;  /* for timed waits */
    uint32_t unlock_generation;
#else
    pthread_mutex_t  mtx;
#endif

} sys_mutex_info;

extern sys_mutex_info g_sys_mutexes[SYS_MUTEX_MAX];

/* Pin atomically before inspecting/using a slot. A successful pin
 * prevents destruction/reinitialization until unpin, including native lock
 * acquisition and release. Each live condition retains a pin. */
sys_mutex_info* sys_mutex_pin(uint32_t id);
void sys_mutex_unpin(sys_mutex_info* m);
#ifdef _WIN32
void sys_mutex_notify_unlocked(sys_mutex_info* m);
#endif
static inline uint64_t sys_mutex_owner(const sys_mutex_info* m) { return __atomic_load_n(&m->owner_tid, __ATOMIC_ACQUIRE); }
static inline int sys_mutex_depth(const sys_mutex_info* m) { return __atomic_load_n(&m->lock_count, __ATOMIC_ACQUIRE); }
typedef struct { uint64_t tid; int depth; } sys_mutex_ownership;
static inline sys_mutex_ownership sys_mutex_snapshot(const sys_mutex_info* m) {
    sys_mutex_ownership v;
    unsigned begin, end;
    for (;;) {
        begin = __atomic_load_n(&m->owner_seq, __ATOMIC_SEQ_CST);
        if (begin & 1u) continue;
        v.tid = __atomic_load_n(&m->owner_tid, __ATOMIC_SEQ_CST);
        v.depth = __atomic_load_n(&m->lock_count, __ATOMIC_SEQ_CST);
        end = __atomic_load_n(&m->owner_seq, __ATOMIC_SEQ_CST);
        if (begin == end) return v;
    }
}
/* Writers own the native mutex, including the final pre-unlock publication. */
static inline void sys_mutex_publish_owner(sys_mutex_info* m, uint64_t tid, int depth) {
    __atomic_add_fetch(&m->owner_seq, 1, __ATOMIC_SEQ_CST);
    __atomic_store_n(&m->owner_tid, tid, __ATOMIC_SEQ_CST);
    __atomic_store_n(&m->lock_count, depth, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&m->owner_seq, 1, __ATOMIC_SEQ_CST);
}

/* Syscall handlers */
int64_t sys_mutex_create(ppu_context* ctx);
int64_t sys_mutex_destroy(ppu_context* ctx);
int64_t sys_mutex_lock(ppu_context* ctx);
int64_t sys_mutex_trylock(ppu_context* ctx);
int64_t sys_mutex_unlock(ppu_context* ctx);

/* Registration */
void sys_mutex_init(lv2_syscall_table* tbl);

#ifdef __cplusplus
}
#endif

#endif /* SYS_MUTEX_H */
