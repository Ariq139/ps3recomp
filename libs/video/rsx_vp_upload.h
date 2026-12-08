/* Shared state updates for the RSX vertex-program and constant upload windows.
 * Keep the scalar method handler and the bounded FIFO bulk path on the same
 * architectural writes so their ordering and side effects cannot drift. */
#ifndef PS3RECOMP_RSX_VP_UPLOAD_H
#define PS3RECOMP_RSX_VP_UPLOAD_H

#include "rsx_dispatch.h"

#define RSX_VP_UPLOAD_INST       0x0B80u
#define RSX_VP_UPLOAD_FROM_ID    0x1E9Cu
#define RSX_VP_UPLOAD_CONST      0x1F00u
#define RSX_VP_UPLOAD_CONST_ID   0x1EFCu

enum {
    RSX_VP_UPLOAD_NONE = 0,
    RSX_VP_UPLOAD_PROGRAM = 1,
    RSX_VP_UPLOAD_CONSTANT = 2
};

static inline void rsx_dispatch_constant_write(rsx_dispatch* rsx, u32 slot,
                                                u32 lane, u32 value)
{
    if (rsx->constants_track && rsx->constants[slot][lane] != value)
        rsx->constants_dirty |= 1u << (slot / 16u);
    rsx->constants[slot][lane] = value;
}

/* Window-specific helpers shared by scalar and already validated packets. */
static inline void rsx_dispatch_vp_program_word(rsx_dispatch* rsx, u32 word, u32 arg)
{
    const u32 lane = word & 3u;
    u32* load = &rsx->regs[RSX_VP_UPLOAD_FROM_ID >> 2];
    const u32 pos = *load * 4u + lane;
    if (pos < RSX_DSP_VP_WORDS) {
        if (rsx->vp_generation.epoch && rsx->vp[pos] != arg)
            rsx_vp_generation_mark(&rsx->vp_generation, pos * 4u, 4u);
        rsx->vp[pos] = arg;
    }
    if (lane == 3u) ++*load;
}

static inline void rsx_dispatch_vp_constant_word(rsx_dispatch* rsx, u32 word, u32 arg)
{
    const u32 slot = rsx->regs[RSX_VP_UPLOAD_CONST_ID >> 2] + (word >> 2);
    if (slot < RSX_DSP_NUM_CONSTANTS)
        rsx_dispatch_constant_write(rsx, slot, word & 3u, arg);
}

/* Apply the upload-window state for one method. The ordinary method handler
 * owns seen[] and regs[] updates; callers that model scalar dispatch do those
 * first, then use this helper for the upload-specific state. */
static inline int rsx_dispatch_vp_upload_word(rsx_dispatch* rsx, u32 method,
                                              u32 arg)
{
    if (method >= RSX_VP_UPLOAD_INST &&
        method < RSX_VP_UPLOAD_INST + 32u * 4u) {
        rsx_dispatch_vp_program_word(rsx, (method - RSX_VP_UPLOAD_INST) >> 2, arg);
        return RSX_VP_UPLOAD_PROGRAM;
    }

    if (method >= RSX_VP_UPLOAD_CONST &&
        method < RSX_VP_UPLOAD_CONST + 32u * 4u) {
        rsx_dispatch_vp_constant_word(rsx, (method - RSX_VP_UPLOAD_CONST) >> 2, arg);
        return RSX_VP_UPLOAD_CONSTANT;
    }

    return RSX_VP_UPLOAD_NONE;
}

#endif
