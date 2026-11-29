#ifndef PS3RECOMP_SPU_DMA_PUT_RUNS_H
#define PS3RECOMP_SPU_DMA_PUT_RUNS_H
#include "spu_coh_bitmap.h"
#include <stdint.h>
#include <string.h>

/* Only for nonwrapping spans of at most 192 lines. Reservation marks are
 * monotonic. Copy each unmarked run once; defer all observed marked lines.
 * A mark appearing during the unlocked copy is handled by the fresh locked
 * scan, NEVER by replaying bytes that might overwrite a peer's commit. */
static inline uint32_t spu_put_line_end(uint32_t ea, uint32_t size, uint32_t line)
{
    uint64_t end = (uint64_t)line + 128u - ea;
    return end < size ? (uint32_t)end : size;
}
static inline void spu_put_copy_runs(uint8_t* dst, const uint8_t* src,
    uint32_t ea, uint32_t size, uint64_t deferred[3])
{
    const uint32_t first = ea & ~127u, last = (ea + size - 1u) & ~127u;
    uint32_t cursor = 0;
    for (uint32_t line = spu_coh_next_reserved(first, last); line != UINT32_MAX;) {
        const uint32_t lo = line > ea ? line - ea : 0u;
        if (lo > cursor) memcpy(dst + cursor, src + cursor, lo - cursor);
        const uint32_t i = (line - first) >> 7;
        deferred[i >> 6] |= UINT64_C(1) << (i & 63u);
        cursor = spu_put_line_end(ea, size, line);
        if (line == last) break;
        line = spu_coh_next_reserved(line + 128u, last);
    }
    if (cursor < size) memcpy(dst + cursor, src + cursor, size - cursor);
}
#ifdef __cplusplus
extern "C" {
#endif
void spu_coh_notify_write_except(uint32_t ea, const void* self);
#ifdef __cplusplus
}
#endif
/* The caller holds the lock-line lock throughout this pass. Freshly marked
 * lines that were not deferred receive LR notification without a second copy. */
static inline void spu_put_finish_runs(uint8_t* dst, const uint8_t* src,
    uint32_t ea, uint32_t size, const uint64_t deferred[3], const void* self)
{
    const uint32_t first = ea & ~127u, last = (ea + size - 1u) & ~127u;
    for (uint32_t line = spu_coh_next_reserved(first, last); line != UINT32_MAX;) {
        const uint32_t i = (line - first) >> 7;
        if ((deferred[i >> 6] >> (i & 63u)) & 1u) {
            const uint32_t lo = line > ea ? line - ea : 0u;
            const uint32_t hi = spu_put_line_end(ea, size, line);
            memcpy(dst + lo, src + lo, hi - lo);
        }
        spu_coh_notify_write_except(line, self);
        if (line == last) break;
        line = spu_coh_next_reserved(line + 128u, last);
    }
}
#endif
