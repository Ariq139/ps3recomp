#ifndef PS3RECOMP_SPU_NATIVE_JOB_REGISTRY_H
#define PS3RECOMP_SPU_NATIVE_JOB_REGISTRY_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Only immutable queue snapshots are eligible. Guest payload memory is not
 * part of these snapshots; a replacement must honor its original DMA and
 * synchronization contract. No legacy jobchain LS/mailbox bypass. */
typedef struct spu_native_job_invocation {
    uint64_t fingerprint;
    const uint8_t* image;
    uint32_t image_size;
    uint32_t job_ea;
    const uint8_t* descriptor;
    uint32_t descriptor_size;
    int image_id; /* diagnostic only, not the identity key */
} spu_native_job_invocation;

typedef struct spu_native_job_replacement {
    uint64_t fingerprint;
    uint32_t image_size;
    const char* override_env;
    int profile_default;
    /* Both predicates must be side-effect-free. Check exact image identity
     * independently of the legacy 64-bit fingerprint, then all job-specific
     * descriptor, memory, ISA and execution-contract prerequisites. */
    int (*verify_image)(const spu_native_job_invocation*);
    int (*can_execute)(const spu_native_job_invocation*);
    /* Synchronous: zero means fully completed including guest-visible effects.
     * Any nonzero return is terminal failure, NEVER a request to replay. */
    int (*execute)(const spu_native_job_invocation*);
} spu_native_job_replacement;

enum spu_native_job_result {
    SPU_NATIVE_JOB_FAILED = -1,
    SPU_NATIVE_JOB_DECLINED = 0,
    SPU_NATIVE_JOB_COMPLETED = 1
};

static inline int spu_native_job_enabled(const spu_native_job_replacement* e,
    const char* (*lookup)(const char*), int compiled_profile)
{
    const char* v = lookup(e->override_env);
    if (v) return strcmp(v, "1") == 0; /* even empty/invalid overrides win */
    if (!e->profile_default) return 0;
    v = lookup("PS3RECOMP_XRD_OPTIMIZE");
    return v ? strcmp(v, "1") == 0 : compiled_profile != 0;
}

/* The table is immutable before any worker starts. Require a unique match;
 * duplicates or incomplete entries fail closed without calling either job. */
static inline enum spu_native_job_result spu_native_job_try(
    const spu_native_job_replacement* table, size_t count,
    const spu_native_job_invocation* job, const char* (*lookup)(const char*),
    int compiled_profile)
{
    if (!table || !count || !job || !lookup || !job->image || !job->image_size ||
        !job->descriptor || !job->descriptor_size)
        return SPU_NATIVE_JOB_DECLINED;
    const spu_native_job_replacement* e = NULL;
    for (size_t i = 0; i < count; ++i) {
        if (table[i].fingerprint != job->fingerprint ||
            table[i].image_size != job->image_size) continue;
        if (e) return SPU_NATIVE_JOB_DECLINED;
        e = &table[i];
    }
    if (!e || !e->override_env || !e->verify_image || !e->can_execute ||
        !e->execute || !spu_native_job_enabled(e, lookup, compiled_profile) ||
        !e->verify_image(job) || !e->can_execute(job))
        return SPU_NATIVE_JOB_DECLINED;
    return e->execute(job) == 0 ? SPU_NATIVE_JOB_COMPLETED : SPU_NATIVE_JOB_FAILED;
}

#endif
