#ifndef PS3RECOMP_SPU_DMA_LIST_RUNS_H
#define PS3RECOMP_SPU_DMA_LIST_RUNS_H

#include <stdint.h>

/* Only contiguous aligned GET entries in one committed-page-cache region.
 * Never inspect a descriptor that the proposed copy could overwrite. The
 * caller still validates the selected private job and VM accessibility. */
#define SPU_DMA_LIST_RUN_MAX 32u

typedef struct {
    uint32_t ea, lsa, bytes, count;
    uint16_t sizes[SPU_DMA_LIST_RUN_MAX];
} spu_dma_list_run;

static inline uint32_t spu_dma_list_be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static inline unsigned spu_dma_plan_get_run(const uint8_t* ls, uint32_t ls_size,
        uint32_t elem, uint32_t remaining, uint32_t dest, spu_dma_list_run* run)
{
    run->count = run->bytes = 0;
    if (remaining < 2u || (elem & 7u) || (dest & 15u) ||
        elem >= ls_size || dest >= ls_size || remaining > (ls_size - elem) / 8u)
        return 0;
    const uint32_t list_end = elem + remaining * 8u;
    /* If even the first minimum-size copy would overlap the list, don't
     * inspect any subsequent entry. */
    if (dest < list_end && (uint64_t)dest + 16u > elem) return 0;
    run->lsa = dest;
    for (unsigned i = 0; i < remaining && i < SPU_DMA_LIST_RUN_MAX; ++i) {
        /* A previous accepted copy is disjoint from the whole remaining list. */
        const uint8_t* p = ls + elem + i * 8u;
        const uint32_t size = spu_dma_list_be32(p);
        const uint32_t ea = spu_dma_list_be32(p + 4u);
        if (size < 16u || size > 0x4000u || (size & 15u) ||
            (ea & 15u) || ea < 0x10000u || ea > 0x10000000u - size)
            break; /* includes stall, zero length and reserved bits */
        if (!i) run->ea = ea;
        if (ea != run->ea + run->bytes || size > 0x4000u - run->bytes ||
            ((ea + size - 1u) >> 16) != (run->ea >> 16)) break;
        const uint32_t total = run->bytes + size;
        if (total > ls_size - dest ||
            (dest < list_end && (uint64_t)dest + total > elem)) break;
        run->sizes[i] = (uint16_t)size;
        run->bytes = total;
        ++run->count;
    }
    return run->count >= 2u ? run->count : 0u;
}
#endif
