#ifndef PS3RECOMP_RSX_D3D12_MIP_PLAN_H
#define PS3RECOMP_RSX_D3D12_MIP_PLAN_H

#include <stdint.h>

/* Validate the 32-bit guest mip-chain arithmetic before using it for reads. */
static inline int rsx_d3d12_mip_span_add(uint64_t* total, uint32_t offset,
    uint32_t row_bytes, uint32_t rows, uint32_t face_bytes)
{
    const uint64_t bytes = (uint64_t)row_bytes * rows;
    if (!bytes || bytes != face_bytes || offset != *total ||
        bytes > UINT32_MAX - *total) return 0;
    *total += bytes;
    return 1;
}

/* Cube faces start at the next 128-byte boundary after the complete chain.
 * The legacy checksum length is a u32; reject unrepresentable spans. */
static inline int rsx_d3d12_mip_span_finish(uint64_t total, unsigned faces,
    uint32_t* stride, uint32_t* bytes)
{
    if (!total || total > UINT32_MAX || (faces != 1 && faces != 6)) return 0;
    const uint64_t aligned = faces == 6 ? (total + 127u) & ~UINT64_C(127) : total;
    if (aligned > UINT32_MAX / faces) return 0;
    *stride = (uint32_t)aligned;
    *bytes = (uint32_t)(aligned * faces);
    return 1;
}

/* Validate D3D12's returned placement and reserve complete padded rows for
 * the decoder. GetCopyableFootprints may omit the last row's trailing pad. */
static inline int rsx_d3d12_upload_range(uint64_t offset, uint32_t pitch,
    uint32_t rows, uint64_t row_bytes, uint64_t* end)
{
    if ((offset & 511u) || (pitch & 255u) || !rows || !row_bytes ||
        pitch < row_bytes || offset < *end) return 0;
    const uint64_t bytes = (uint64_t)pitch * rows;
    if (bytes > UINT64_MAX - offset) return 0;
    *end = offset + bytes;
    return 1;
}

#endif
