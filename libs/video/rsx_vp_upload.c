#include "rsx_vp_upload.h"

#include <stdlib.h>

/* Bulk form of the incrementing shader upload windows. Reject a malformed
 * packet before touching guest-visible RSX state. */
int rsx_dispatch_vp_run(rsx_dispatch* rsx, u32 method, const u8* src, u32 count)
{
    if (!rsx || !src || !count || count > 32u || (method & 3u))
        return 0;

    const int program = method >= RSX_VP_UPLOAD_INST &&
        method < RSX_VP_UPLOAD_INST + 32u * 4u &&
        count <= (RSX_VP_UPLOAD_INST + 32u * 4u - method) / 4u;
    const int constant = method >= RSX_VP_UPLOAD_CONST &&
        method < RSX_VP_UPLOAD_CONST + 32u * 4u &&
        count <= (RSX_VP_UPLOAD_CONST + 32u * 4u - method) / 4u;
    if (!program && !constant)
        return 0;

    static int diagnostics = -1;
    if (diagnostics < 0)
        diagnostics = getenv("RSX_CONST_LOG") != NULL;
    if (diagnostics)
        return 0;

    const u32 idx = method >> 2;
    u32 words[32];
    for (u32 i = 0; i < count; ++i) {
        const u8* p = src + i * 4u;
        words[i] = ((u32)p[0] << 24) | ((u32)p[1] << 16) |
                   ((u32)p[2] << 8) | p[3];
    }

    for (u32 i = 0; i < count; ++i) {
        const u32 word_method = method + i * 4u;
        ++rsx->seen[(word_method >> 2)];
        rsx->regs[(word_method >> 2)] = words[i];
        (void)rsx_dispatch_vp_upload_word(rsx, word_method, words[i]);
    }
    return 1;
}
