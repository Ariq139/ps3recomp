#ifndef PS3RECOMP_SPU_JOB_HEADER_H
#define PS3RECOMP_SPU_JOB_HEADER_H
#include "spu_stage_copy_plan.h"

/* CellSpursJobHeader (48 bytes); preserve the runtime's existing low-EA
 * extraction, byte-to-entry counts and quadword-to-byte conversions. */
enum {
    JH_EA_BINARY           = 0x00,
    JH_SIZE_BINARY         = 0x08,
    JH_SIZE_DMA_LIST       = 0x0A,
    JH_EA_HIGH_INPUT       = 0x0C,
    JH_USE_INOUT_BUFFER    = 0x10,
    JH_SIZE_IN_OR_INOUT    = 0x14,
    JH_SIZE_OUT            = 0x18,
    JH_SIZE_STACK          = 0x1C,
    JH_SIZE_SCRATCH        = 0x1E,
    JH_EA_HIGH_CACHE       = 0x20,
    JH_SIZE_CACHE_DMA_LIST = 0x24,
    JH_JOB_TYPE            = 0x2C,
    JH_SIZE                = 0x30,
};

typedef struct {
    uint32_t ea_bin, size_bin, n_dma, use_io, size_io, size_out;
    uint32_t size_stk, size_scr, n_cache;
} spu_job_header_fields;

static inline uint32_t spu_job_header_be16(const uint8_t* p)
{
    return ((uint32_t)p[0]<<8) | p[1];
}

/* Require the same complete, nonwrapping immutable descriptor shapes as
 * direct list staging. Other descriptors keep the original field readers,
 * including their live guest fallback for unavailable snapshot bytes. */
static inline const uint8_t* spu_job_snapshot_header(const uint8_t* desc,
    uint32_t ea, uint32_t size)
{
    if (!desc || (size != 128u && size != 256u) ||
        (uint64_t)ea + size > UINT64_C(0x100000000)) return NULL;
    return desc;
}

static inline spu_job_header_fields spu_job_decode_header(const uint8_t* d)
{
    return (spu_job_header_fields){
        spu_stage_be32(d+JH_EA_BINARY+4) & ~1u,
        spu_job_header_be16(d+JH_SIZE_BINARY) << 4,
        spu_job_header_be16(d+JH_SIZE_DMA_LIST) / 8u,
        spu_stage_be32(d+JH_USE_INOUT_BUFFER),
        spu_stage_be32(d+JH_SIZE_IN_OR_INOUT),
        spu_stage_be32(d+JH_SIZE_OUT),
        spu_job_header_be16(d+JH_SIZE_STACK) << 4,
        spu_job_header_be16(d+JH_SIZE_SCRATCH) << 4,
        spu_stage_be32(d+JH_SIZE_CACHE_DMA_LIST) / 8u
    };
}
#endif
