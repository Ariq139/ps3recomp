#ifndef PS3RECOMP_XRD664_JQ_WORKER_DEFAULTS_H
#define PS3RECOMP_XRD664_JQ_WORKER_DEFAULTS_H

#include "../p5_host_optimization_defaults.h"

/* Set before the runtime caches its worker count. The measured XRD664 JQ
 * workload saturated one lane. A second lane can service independent jobs
 * while the first is occupied; the existing JQ barrier and tag predicates
 * still control eligibility. Keep the SDK/other runner defaults unchanged. */
static inline void p5_feb16_set_jq_worker_default(void)
{
#if defined(PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS)
    p5_set_env_default("SPURS_JQ_WORKERS", "2");
    /* Reuse only byte-validated, lifetime-pinned snapshots. Idle images
     * are bounded by the existing directory's 64 slots and 64 KiB limit. */
    p5_set_env_default("SPURS_JQ_ALLOC_RECYCLE", "1");
    p5_set_env_default("SPURS_JQ_SHARED_FINGERPRINT", "1");
    p5_set_env_default("SPURS_JQ_PERSIST_IMAGES", "1");
    /* Clear only bytes not unconditionally overwritten before execution. */
    p5_set_env_default("SPU_JOB_RESET_RANGES", "1");
    /* Existing owner-generation validation prevents stale MFC lookup hits;
     * detached slots are reinitialized for every new virtual owner. */
    p5_set_env_default("SPU_MFC_LOOKUP_CACHE", "1");
    p5_set_env_default("SPU_MFC_RECYCLE", "1");
#endif
    fprintf(stderr, "[host-opt] XRD664 SPURS_JQ_WORKERS=%s "
            "SPURS_JQ_ALLOC_RECYCLE=%s SPURS_JQ_SHARED_FINGERPRINT=%s "
            "SPURS_JQ_PERSIST_IMAGES=%s SPU_JOB_RESET_RANGES=%s "
            "SPU_MFC_LOOKUP_CACHE=%s SPU_MFC_RECYCLE=%s\n",
            p5_env_value("SPURS_JQ_WORKERS"), p5_env_value("SPURS_JQ_ALLOC_RECYCLE"),
            p5_env_value("SPURS_JQ_SHARED_FINGERPRINT"), p5_env_value("SPURS_JQ_PERSIST_IMAGES"),
            p5_env_value("SPU_JOB_RESET_RANGES"), p5_env_value("SPU_MFC_LOOKUP_CACHE"),
            p5_env_value("SPU_MFC_RECYCLE"));
}

#endif
