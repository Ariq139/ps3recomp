#include "rsx_vp_upload.h"

#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static inline u32 rsx_run_be32(const u8* p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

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

    /* Preserve the old snapshot semantics for an aliased source. Ordinary
     * FIFO packets reside outside the dispatch object and need no temp copy. */
    const uintptr_t p = (uintptr_t)src, state = (uintptr_t)rsx;
    u8 snapshot[32u * 4u];
    if ((p >= state && p - state < sizeof(*rsx)) ||
        (p < state && state - p < (uintptr_t)count * 4u)) {
        memcpy(snapshot, src, count * 4u);
        src = snapshot;
    }
    const u32 idx = method >> 2;
    if (program) {
        const u32 first = (method - RSX_VP_UPLOAD_INST) >> 2;
        for (u32 i = 0; i < count; ++i) {
            const u32 value = rsx_run_be32(src + i * 4u);
            ++rsx->seen[idx + i];
            rsx->regs[idx + i] = value;
            rsx_dispatch_vp_program_word(rsx, first + i, value);
        }
    } else {
        const u32 first = (method - RSX_VP_UPLOAD_CONST) >> 2;
        for (u32 i = 0; i < count; ++i) {
            const u32 value = rsx_run_be32(src + i * 4u);
            ++rsx->seen[idx + i];
            rsx->regs[idx + i] = value;
            rsx_dispatch_vp_constant_word(rsx, first + i, value);
        }
    }
    return 1;
}
