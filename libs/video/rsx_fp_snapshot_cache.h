#ifndef PS3RECOMP_RSX_FP_SNAPSHOT_CACHE_H
#define PS3RECOMP_RSX_FP_SNAPSHOT_CACHE_H

#include <stdint.h>
#include <string.h>

#define RSX_FP_SNAPSHOT_MAX_CONSTANTS 128u
#define RSX_FP_SNAPSHOT_STRIDE 2304u
#define RSX_FP_SNAPSHOT_ALPHA_BYTES 12u

/* Only compare and publish bytes defined by PSConstants: the guest CONST
 * vec4s and fp_alpha.xyz. Padding and the dummy vec4 for zero constants are
 * never read by the generated shader. Slot owners remain immutable until
 * the submission fence retires; reset when acquiring a new submission slot. */
typedef struct {
    uint32_t valid, program, code_hash, count, slot;
    unsigned char constants[RSX_FP_SNAPSHOT_MAX_CONSTANTS * 16u];
    unsigned char alpha[RSX_FP_SNAPSHOT_ALPHA_BYTES];
} rsx_fp_snapshot_cache;

static inline uint32_t rsx_fp_snapshot_record(rsx_fp_snapshot_cache* cache,
    uint32_t program, uint32_t code_hash, uint32_t count, const void* constants,
    const void* alpha, uint32_t slot, void* upload)
{
    /* Caller has validated the metadata extent and reserved this slot. */
    const uint32_t bytes = count * 16u;
    if (cache->valid && cache->program == program && cache->code_hash == code_hash &&
        cache->count == count && !memcmp(cache->alpha, alpha, RSX_FP_SNAPSHOT_ALPHA_BYTES) &&
        (!bytes || !memcmp(cache->constants, constants, bytes))) return cache->slot;
    unsigned char* dst = (unsigned char*)upload + (uint64_t)slot * RSX_FP_SNAPSHOT_STRIDE;
    if (bytes) {
        memcpy(dst, constants, bytes);
        memcpy(cache->constants, constants, bytes);
    }
    memcpy(dst + (count ? bytes : 16u), alpha, RSX_FP_SNAPSHOT_ALPHA_BYTES);
    memcpy(cache->alpha, alpha, RSX_FP_SNAPSHOT_ALPHA_BYTES);
    cache->program = program;
    cache->code_hash = code_hash;
    cache->count = count;
    cache->slot = slot;
    cache->valid = 1;
    return slot;
}

#endif
