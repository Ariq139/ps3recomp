#ifndef PS3RECOMP_RSX_FP_METADATA_CACHE_H
#define PS3RECOMP_RSX_FP_METADATA_CACHE_H
#include "rsx_fp_decompiler.h"
#include "rsx_fp_dirty_mask.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "../../include/ps3emu/ps3_opt_env.h"

#define RSX_FP_METADATA_BYTES 4096u
/* Every constant follows a 16-byte instruction, so at most 128 payloads
 * fit in the bounded metadata scan. */
#define RSX_FP_METADATA_OFFSETS (RSX_FP_METADATA_BYTES / 32u)
#if RSX_FP_METADATA_OFFSETS != RSX_FP_DIRTY_MASK_CAPACITY
#error FP dirty mask capacity mismatch
#endif
typedef struct {
    const u8* source;
    u32 bytes, hash, units;
    u64 watch_epoch;
    /* Derived metadata survives a validated constant-payload refresh. */
    rsx_fp_texture_usage usage;
    int usage_state, structural_valid;
    u64 structural_seed, structural_hash;
    u8 snapshot[RSX_FP_METADATA_BYTES];
    u32 offsets[RSX_FP_METADATA_OFFSETS];
    /* A bounded 4 KiB program cannot contain 2048 vec4s. Keeping only
     * the maximum possible 128 cuts the working set without changing
     * the unrestricted decompiler's public constant block. */
    struct {
        u32 count;
        u32 values[RSX_FP_METADATA_OFFSETS][4];
    } constants;
    u8 dirty[RSX_FP_METADATA_OFFSETS];
    u32 dirty_count;
    rsx_fp_dirty_mask dirty_mask;
} rsx_fp_metadata;
typedef struct {
    rsx_fp_metadata entries[64];
    unsigned char next[32];
    u64 decoded_vectors, deferred_refreshes;
    u64 sparse_decodes, dirty_slots_skipped;
    /* Optional backend-owned guest watch callbacks. Zero-initialized caches
     * (including tests and non-guest consumers) keep exact comparisons. */
    u64 (*watch_arm)(const u8*,u32);
    int (*watch_clean)(const u8*,u32,u64);
    u64 watch_hits,watch_audits;
    int watch_failed;
} rsx_fp_metadata_cache;

static inline rsx_fp_metadata* rsx_fp_metadata_slot(rsx_fp_metadata_cache* cache,
                                                  const u8* code, int associative)
{
    const uintptr_t key = (uintptr_t)code >> 4;
    if (!associative) return &cache->entries[key & 63u];
    const unsigned set = (unsigned)(key ^ (key >> 9) ^ (key >> 19)) & 31u;
    rsx_fp_metadata* a = &cache->entries[set*2u];
    unsigned way = cache->next[set];
    for (unsigned i=0;i<2;++i) {
        if (a[i].bytes && a[i].source == code) { way=i; break; }
        if (!a[i].bytes) way=i;
    }
    cache->next[set] = (unsigned char)(way ^ 1u);
    return &a[way];
}

static inline void rsx_fp_metadata_mark_all(rsx_fp_metadata* e, int indexed)
{
    memset(e->dirty, 1, e->constants.count);
    e->dirty_count = e->constants.count;
    if (indexed) rsx_fp_dirty_mask_mark_all(&e->dirty_mask, e->dirty_count);
}

static inline void rsx_fp_metadata_decode_one(rsx_fp_metadata* e, u32 i)
{
    for (u32 component = 0; component < 4; ++component)
        e->constants.values[i][component] = rsx_fp_sanitize_constant_word(
            rsx_fp_read_word(e->snapshot + e->offsets[i] + component * 4u));
    e->dirty[i] = 0;
}

/* Dirty payloads belong to the exact captured program bytes. Code-only
 * readers never access the potentially stale values. Decode on the next
 * constant consumer, including a full-snapshot cache hit. */
static inline void rsx_fp_metadata_decode_dirty(rsx_fp_metadata_cache* cache,
    rsx_fp_metadata* e, int indexed)
{
    if (!e->dirty_count) return;
    /* Dense/cold refreshes retain the original ascending byte scan. */
    if (indexed && e->dirty_count <= 16u && e->constants.count >= 16u &&
        e->dirty_count * 2u <= e->constants.count) {
        ++cache->sparse_decodes;
        cache->dirty_slots_skipped += e->constants.count - e->dirty_count;
        for (unsigned w = 0; w < RSX_FP_DIRTY_MASK_WORDS; ++w) {
            uint32_t bits = e->dirty_mask.words[w];
            while (bits) {
                const u32 i = w * 32u + rsx_fp_dirty_mask_first(bits);
                rsx_fp_metadata_decode_one(e, i);
                bits &= bits - 1u;
            }
        }
    } else {
        for (u32 i = 0; i < e->constants.count; ++i) {
            if (!e->dirty[i]) continue;
            rsx_fp_metadata_decode_one(e, i);
        }
    }
    if (indexed) memset(&e->dirty_mask, 0, sizeof(e->dirty_mask));
    cache->decoded_vectors += e->dirty_count;
    e->dirty_count = 0;
}

/* Arm BEFORE confirming the stored snapshot against live memory. A write
 * during confirmation invalidates the stamp. Never watch an unvalidated
 * program extent, or treat a hash match as proof of unchanged bytes. */
static inline void rsx_fp_metadata_watch_publish(rsx_fp_metadata_cache* cache,
    rsx_fp_metadata* e)
{
    e->watch_epoch=0;
    if(!cache->watch_arm || !cache->watch_clean || cache->watch_failed ||
       e->bytes<512u)return;
    const u64 epoch=cache->watch_arm(e->source,e->bytes);
    if(epoch && !memcmp(e->snapshot,e->source,e->bytes) &&
       cache->watch_clean(e->source,e->bytes,epoch))e->watch_epoch=epoch;
}

static rsx_fp_metadata* rsx_fp_metadata_get_impl(rsx_fp_metadata_cache* cache,
    const u8* code, int need_constants)
{
    if (!code) return NULL;
    static int associative = -1, partial_refresh = -1, lazy_constants = -1, indexed_dirty = -1;
    if (associative < 0) {
        const char* mode = ps3_opt_env("RSX_FP_METADATA_ASSOC");
        associative = mode && !strcmp(mode, "1");
        mode = ps3_opt_env("RSX_FP_METADATA_PARTIAL_REFRESH");
        partial_refresh = mode && !strcmp(mode, "1");
        mode = ps3_opt_env("RSX_FP_METADATA_LAZY_CONSTANTS");
        lazy_constants = mode && !strcmp(mode, "1");
        mode = ps3_opt_env("RSX_FP_METADATA_DIRTY_MASK");
        indexed_dirty = mode && !strcmp(mode, "1");
    }
    const int decode_now = need_constants || !lazy_constants;
    rsx_fp_metadata* e = rsx_fp_metadata_slot(cache, code, associative);
    if (e->bytes && e->source == code) {
        if(e->watch_epoch && cache->watch_clean && !cache->watch_failed &&
           cache->watch_clean(code,e->bytes,e->watch_epoch)) {
            if((++cache->watch_audits&31u)!=0 ||
               !memcmp(e->snapshot,code,e->bytes)) {
                ++cache->watch_hits;
                if(decode_now)rsx_fp_metadata_decode_dirty(cache,e,indexed_dirty);
                return e;
            }
            if(cache->watch_clean(code,e->bytes,e->watch_epoch))cache->watch_failed=1;
        }
        e->watch_epoch=0;
        if (!memcmp(e->snapshot, code, e->bytes)) {
            rsx_fp_metadata_watch_publish(cache,e);
            if (decode_now) rsx_fp_metadata_decode_dirty(cache, e, indexed_dirty);
            return e;
        }

        /* Validate ALL instruction bytes, including END and CONST operand
         * encoding. Refresh from the same captured bytes, never from a
         * second live read. Payload bytes alone may differ. */
        u8 captured[RSX_FP_METADATA_BYTES];
        memcpy(captured, code, e->bytes);
        u32 start = 0, i;
        for (i = 0; i < e->constants.count; ++i) {
            const u32 off = e->offsets[i];
            if (memcmp(e->snapshot + start, captured + start, off - start)) break;
            start = off + 16u;
        }
        if (i == e->constants.count &&
            !memcmp(e->snapshot + start, captured + start, e->bytes - start)) {
            if (!partial_refresh) rsx_fp_metadata_mark_all(e, indexed_dirty);
            else for (i = 0; i < e->constants.count; ++i) {
                const u32 off = e->offsets[i];
                if (!e->dirty[i] && memcmp(e->snapshot + off, captured + off, 16u)) {
                    e->dirty[i] = 1;
                    ++e->dirty_count;
                    if (indexed_dirty) rsx_fp_dirty_mask_mark(&e->dirty_mask, i);
                }
            }
            memcpy(e->snapshot, captured, e->bytes);
            rsx_fp_metadata_watch_publish(cache,e);
            if (decode_now) rsx_fp_metadata_decode_dirty(cache, e, indexed_dirty);
            else if (e->dirty_count) ++cache->deferred_refreshes;
            return e;
        }
    }
    const u32 bytes = rsx_fp_program_size(code, RSX_FP_METADATA_BYTES);
    if (!bytes || bytes > RSX_FP_METADATA_BYTES) return NULL;
    /* Capture only the validated extent; never blindly read 4096 guest bytes.
     * A single structural walk computes hash, sampler mask and CONST layout
     * from that immutable copy. A malformed or raced capture cannot publish
     * partial cache metadata. */
    u8 captured[RSX_FP_METADATA_BYTES];
    memcpy(captured, code, bytes);
    u32 captured_bytes = 0, units = 0, count = 0;
    u32 offsets[RSX_FP_METADATA_OFFSETS];
    const u32 hash = rsx_fp_code_hash_layout(captured, bytes, &captured_bytes,
        &units, offsets, RSX_FP_METADATA_OFFSETS, &count);
    if (captured_bytes != bytes || count > RSX_FP_METADATA_OFFSETS) return NULL;
    e->source = code; e->bytes = bytes; e->hash = hash; e->units = units;
    e->usage_state=0; e->structural_valid=0;
    e->constants.count = count;
    memcpy(e->offsets, offsets, count * sizeof(offsets[0]));
    memcpy(e->snapshot, captured, bytes);
    rsx_fp_metadata_watch_publish(cache,e);
    rsx_fp_metadata_mark_all(e, indexed_dirty);
    if (decode_now) rsx_fp_metadata_decode_dirty(cache, e, indexed_dirty);
    else if (count) ++cache->deferred_refreshes;
    return e;
}

/* Retain the exact seeded 64-bit hash, rather than substituting a
 * different hash or treating a hash match as proof of code identity. */
static inline int rsx_fp_metadata_usage(rsx_fp_metadata* e,rsx_fp_texture_usage* out)
{
    if(!e->usage_state)
        e->usage_state=rsx_fp_analyze_texture_usage(e->snapshot,e->bytes,&e->usage)?2:1;
    *out=e->usage;
    return e->usage_state==2;
}
static inline u64 rsx_fp_metadata_structural(rsx_fp_metadata* e,u64 seed)
{
    if(!e->structural_valid || e->structural_seed!=seed) {
        e->structural_hash=rsx_fp_structural_hash(e->snapshot,e->bytes,seed);
        e->structural_seed=seed;
        e->structural_valid=1;
    }
    return e->structural_hash;
}

static inline const rsx_fp_metadata* rsx_fp_metadata_get(rsx_fp_metadata_cache* cache,
    const u8* code)
{
    return rsx_fp_metadata_get_impl(cache, code, 1);
}

/* Code-only consumers get values, not a pointer to possibly stale constants.
 * Validate the guest program on every call, just like the recording path. */
static inline int rsx_fp_metadata_get_code(rsx_fp_metadata_cache* cache, const u8* code,
    u32* hash, u32* bytes, u32* units)
{
    const rsx_fp_metadata* e = rsx_fp_metadata_get_impl(cache, code, 0);
    if (!e) return 0;
    if (hash) *hash = e->hash;
    if (bytes) *bytes = e->bytes;
    if (units) *units = e->units;
    return 1;
}
#endif
