#ifndef PS3RECOMP_SPU_NATIVE_JOBS_XRD_H
#define PS3RECOMP_SPU_NATIVE_JOBS_XRD_H
#include "spu_native_job_registry.h"

/* The pre-staging registry stays empty: no replacement has been authorized
 * to bypass the manager lifecycle. The explicitly gated staged runtime has
 * its own three-entry registry in spu_native_xrd_runtime.c. */
static const spu_native_job_replacement spu_xrd_native_jobs[] = {
    {0, 0, NULL, 0, NULL, NULL, NULL}
};
#define SPU_XRD_NATIVE_JOB_COUNT \
    (sizeof(spu_xrd_native_jobs) / sizeof(spu_xrd_native_jobs[0]) - 1u)
#if defined(PS3RECOMP_XRD_OPTIMIZE) && PS3RECOMP_XRD_OPTIMIZE
#define SPU_XRD_NATIVE_COMPILED_PROFILE 1
#else
#define SPU_XRD_NATIVE_COMPILED_PROFILE 0
#endif
#endif
