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
#endif
    fprintf(stderr, "[host-opt] XRD664 SPURS_JQ_WORKERS=%s\n",
            p5_env_value("SPURS_JQ_WORKERS"));
}

#endif
