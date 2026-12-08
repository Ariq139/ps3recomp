/* Diagnostic-only outlined SPU loop counters. Normal builds emit no calls.
 * Aggregate completed invocations across worker threads; timing is wall time,
 * not a game frame measurement. Keep lock/I/O outside the measured interval. */
#ifndef PS3RECOMP_SPU_OUTLINE_PROFILE_H
#define PS3RECOMP_SPU_OUTLINE_PROFILE_H
#include "spu_context.h"
#include <stdatomic.h>
#include <inttypes.h>
#include <stdio.h>

double spu_job_profile_now(void);

enum {
    SPU_OUTLINE_GUARD, SPU_OUTLINE_OWNERSHIP, SPU_OUTLINE_INTERRUPT,
    SPU_OUTLINE_UNINITIALIZED, SPU_OUTLINE_REASON_COUNT
};
typedef struct {
    uint64_t iterations;
    unsigned native, specialized;
} spu_outline_sample;
typedef struct {
    atomic_flag lock;
    uint64_t calls, native, native_iterations, reference_iterations;
    uint64_t specialized, specialized_iterations;
    uint64_t fallback[SPU_OUTLINE_REASON_COUNT];
    double native_seconds, reference_seconds;
} spu_outline_stats;

static inline void spu_outline_record(spu_outline_stats* s, int image,
                                      uint32_t pc, const spu_outline_sample* sample,
                                      unsigned reason, double elapsed)
{
    if (elapsed < 0.0) elapsed = 0.0;
    while (atomic_flag_test_and_set_explicit(&s->lock, memory_order_acquire)) {}
    ++s->calls;
    if (sample->native) {
        ++s->native;
        s->native_iterations += sample->iterations;
        s->native_seconds += elapsed;
        if (sample->specialized) {
            ++s->specialized;
            s->specialized_iterations += sample->iterations;
        }
    } else {
        ++s->fallback[reason < SPU_OUTLINE_REASON_COUNT ? reason : SPU_OUTLINE_GUARD];
        s->reference_iterations += sample->iterations;
        s->reference_seconds += elapsed;
    }
    /* First completion establishes activation; subsequent lines are cumulative.
     * Print under the per-site lock to keep snapshots ordered for that site.
     * There is intentionally no atexit hook racing worker shutdown. */
    if (s->calls == 1 || (s->calls & 255u) == 0) {
        fprintf(stderr,
            "[SPU-OUTLINE] image=%d pc=0x%05X calls=%" PRIu64
            " native=%" PRIu64 " reference=%" PRIu64
            " native_iter=%" PRIu64 " reference_iter=%" PRIu64
            " guard=%" PRIu64 " ownership=%" PRIu64 " irq=%" PRIu64
            " uninitialized=%" PRIu64 " native_s=%.9f reference_s=%.9f"
            " specialized=%" PRIu64 " specialized_iter=%" PRIu64 "\n",
            image, (unsigned)pc, s->calls, s->native, s->calls-s->native,
            s->native_iterations, s->reference_iterations,
            s->fallback[SPU_OUTLINE_GUARD], s->fallback[SPU_OUTLINE_OWNERSHIP],
            s->fallback[SPU_OUTLINE_INTERRUPT], s->fallback[SPU_OUTLINE_UNINITIALIZED],
            s->native_seconds, s->reference_seconds,
            s->specialized, s->specialized_iterations);
    }
    atomic_flag_clear_explicit(&s->lock, memory_order_release);
}
#endif
