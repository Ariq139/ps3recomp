#ifndef PS3RECOMP_PPU_BULK_RESERVATION_H
#define PS3RECOMP_PPU_BULK_RESERVATION_H
#include <stddef.h>
#include "../spu/spu_coh_bitmap.h"

#ifdef __cplusplus
extern "C" {
#endif
void spu_coh_notify_write(uint32_t addr);
#ifdef __cplusplus
}
#endif

static inline int vm_block_reserved(uint32_t guest_dst, size_t len)
{
    if (len == 0) return 0;
    uint32_t first = guest_dst & ~127u;
    uint32_t last  = (uint32_t)(guest_dst + (len - 1)) & ~127u;
    if (first <= last)
        return spu_coh_next_reserved(first, last) != UINT32_MAX;
    return spu_coh_next_reserved(first, UINT32_MAX) != UINT32_MAX ||
           spu_coh_next_reserved(0, last) != UINT32_MAX;
}

/* Called under the existing lock-line lock. Keep exact ascending line
 * order, including legacy modulo-32-bit ranges, and never cache a bitmap
 * byte across a notification. */
static inline void vm_block_notify_range(uint32_t first, uint32_t last)
{
    uint32_t line = spu_coh_next_reserved(first, last);
    while (line != UINT32_MAX) {
        spu_coh_notify_write(line);
        if (line == (last & ~127u)) break;
        line = spu_coh_next_reserved(line + 128u, last);
    }
}

static inline void vm_block_notify(uint32_t guest_dst, size_t len)
{
    if (!len) return;
    uint32_t first = guest_dst & ~127u;
    uint32_t last  = (uint32_t)(guest_dst + (len - 1)) & ~127u;
    if (first <= last) vm_block_notify_range(first, last);
    else {
        vm_block_notify_range(first, UINT32_MAX);
        vm_block_notify_range(0, last);
    }
}
#endif
