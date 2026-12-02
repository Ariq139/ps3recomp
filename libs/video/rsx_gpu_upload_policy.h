#ifndef PS3RECOMP_RSX_GPU_UPLOAD_POLICY_H
#define PS3RECOMP_RSX_GPU_UPLOAD_POLICY_H
#include <stdint.h>

/* Reserve only a small fraction of the initial local-memory headroom for
 * optional mapped GPU heaps. This is a cap, not an OS residency guarantee. */
static inline uint64_t rsx_gpu_upload_allowance(int supported, uint64_t budget, uint64_t usage)
{
    return supported && budget > usage ? (budget - usage) / 8u : 0u;
}

/* allocate must leave no resource or mapping on failure. Return 2 for GPU
 * upload, 1 for ordinary upload, 0 for failure of both permitted attempts. */
static inline int rsx_gpu_upload_try(uint64_t* allowance, uint64_t bytes, int prefer,
                                     int (*allocate)(void*, int), void* ctx)
{
    if (prefer && bytes && bytes <= *allowance && allocate(ctx, 1)) {
        *allowance -= bytes;
        return 2;
    }
    return allocate(ctx, 0) ? 1 : 0;
}
#endif
