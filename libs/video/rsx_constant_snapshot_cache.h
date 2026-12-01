#ifndef RSX_CONSTANT_SNAPSHOT_CACHE_H
#define RSX_CONSTANT_SNAPSHOT_CACHE_H
#include <stdint.h>
#include <string.h>
#define RSX_CONSTANT_SNAPSHOT_BYTES 8448u
#define RSX_CONSTANT_BANK_BYTES 8192u
typedef struct {int valid;uint32_t slot;unsigned char bytes[RSX_CONSTANT_SNAPSHOT_BYTES];} rsx_constant_snapshot_cache;
static inline uint32_t rsx_constant_snapshot_store(rsx_constant_snapshot_cache* c,
    const void* bytes, uint32_t slot, void* upload)
{
    memcpy((unsigned char*)upload + (uint64_t)slot * RSX_CONSTANT_SNAPSHOT_BYTES,
           bytes, RSX_CONSTANT_SNAPSHOT_BYTES);
    memcpy(c->bytes, bytes, RSX_CONSTANT_SNAPSHOT_BYTES);
    c->valid = 1; c->slot = slot; return slot;
}
static inline uint32_t rsx_constant_snapshot_record(rsx_constant_snapshot_cache* c,
    const void* bytes, uint32_t slot, void* upload)
{
    if (c->valid && !memcmp(c->bytes, bytes, RSX_CONSTANT_SNAPSHOT_BYTES)) return c->slot;
    return rsx_constant_snapshot_store(c, bytes, slot, upload);
}
/* The caller has already assembled the epilogue in scratch, but need not
 * copy the 8 KiB bank unless the snapshot actually changes. Bank must remain
 * stable for this call; it may be scratch itself (diagnostic projection). */
static inline uint32_t rsx_constant_snapshot_record_split(rsx_constant_snapshot_cache* c,
    const void* bank, unsigned char* scratch, uint32_t slot, void* upload)
{
    const uint32_t bank_bytes = RSX_CONSTANT_BANK_BYTES;
    const uint32_t tail_bytes = RSX_CONSTANT_SNAPSHOT_BYTES - bank_bytes;
    if (c->valid && !memcmp(c->bytes + bank_bytes, scratch + bank_bytes, tail_bytes) &&
        !memcmp(c->bytes, bank, bank_bytes)) return c->slot;
    /* Copy the two parts directly: neither destination needs a staged copy
     * of the bank. Preserve the old scratch contents for callers that need
     * them only when bank already aliases scratch (projection diagnostics). */
    unsigned char* dst = (unsigned char*)upload + (uint64_t)slot * RSX_CONSTANT_SNAPSHOT_BYTES;
    memcpy(dst, bank, bank_bytes);
    memcpy(dst + bank_bytes, scratch + bank_bytes, tail_bytes);
    memcpy(c->bytes, bank, bank_bytes);
    memcpy(c->bytes + bank_bytes, scratch + bank_bytes, tail_bytes);
    c->valid = 1; c->slot = slot; return slot;
}
/* Retain the two-part helper for callers without an existing scratch buffer. */
static inline uint32_t rsx_constant_snapshot_record_parts(rsx_constant_snapshot_cache* c,
    const void* bank, const void* tail, uint32_t slot, void* upload)
{
    unsigned char scratch[RSX_CONSTANT_SNAPSHOT_BYTES];
    memcpy(scratch + RSX_CONSTANT_BANK_BYTES, tail,
           RSX_CONSTANT_SNAPSHOT_BYTES - RSX_CONSTANT_BANK_BYTES);
    return rsx_constant_snapshot_record_split(c, bank, scratch, slot, upload);
}
#endif
