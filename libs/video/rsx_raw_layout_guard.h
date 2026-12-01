#ifndef PS3RECOMP_RSX_RAW_LAYOUT_GUARD_H
#define PS3RECOMP_RSX_RAW_LAYOUT_GUARD_H
#include <stdint.h>
/* The raw shader must consume the same analyzed layout as the CPU path.
 * A full 16-slot fallback can only use raw fetch when the analyzed shader
 * really uses all 16 slots; a generic/unknown layout must remain CPU-side. */
static inline int rsx_raw_layout_guard(int full,uint32_t upload_mask,
    uint32_t upload_stride,uint32_t shader_mask,uint32_t shader_stride,
    uint32_t full_stride)
{
    if (!upload_mask || upload_mask!=shader_mask || upload_stride!=shader_stride)
        return 0;
    if (upload_stride==full_stride) return full && upload_mask==0xFFFFu;
    return upload_stride<full_stride;
}
#endif
