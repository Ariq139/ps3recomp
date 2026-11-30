#ifndef PS3RECOMP_RSX_TEXTURE_WATCH_SHADOW_H
#define PS3RECOMP_RSX_TEXTURE_WATCH_SHADOW_H
#include <stdint.h>

/* A bounded experiment, not an alternative texture identity predicate.
 * Arm before reading the upload source; publish only after all source reads
 * finish and the epoch still covers exactly that range. Never rearm on a
 * sparse checksum hit: the unsampled bytes may have changed. */
#define RSX_TEX_WATCH_MIN_BYTES 4096u
#define RSX_TEX_WATCH_MAX_BYTES (1024u * 1024u)
typedef struct {
    uint64_t epoch;
    uint32_t ea, bytes;
    unsigned agreements, skips;
} rsx_tex_watch_stamp;
typedef uint64_t (*rsx_tex_watch_arm_fn)(uint32_t, uint32_t);
typedef int (*rsx_tex_watch_clean_fn)(uint32_t, uint32_t, uint64_t);

static inline int rsx_tex_watch_eligible(uint32_t ea, uint32_t bytes, uint32_t faces)
{
    return ea && faces == 1u && bytes >= RSX_TEX_WATCH_MIN_BYTES &&
        bytes <= RSX_TEX_WATCH_MAX_BYTES &&
        (uint64_t)ea + bytes <= UINT64_C(0x100000000);
}

static inline void rsx_tex_watch_clear(rsx_tex_watch_stamp* stamp)
{
    stamp->epoch = 0;
    stamp->ea = stamp->bytes = 0;
    stamp->agreements = stamp->skips = 0;
}

static inline rsx_tex_watch_stamp rsx_tex_watch_begin(uint32_t ea, uint32_t bytes,
    uint32_t faces, rsx_tex_watch_arm_fn arm)
{
    rsx_tex_watch_stamp stamp = {0};
    if (arm && rsx_tex_watch_eligible(ea, bytes, faces)) {
        stamp.epoch = arm(ea, bytes);
        if (stamp.epoch) { stamp.ea = ea; stamp.bytes = bytes; }
    }
    return stamp;
}

static inline int rsx_tex_watch_clean(const rsx_tex_watch_stamp* stamp,
    uint32_t ea, uint32_t bytes, rsx_tex_watch_clean_fn clean)
{
    return stamp->epoch && stamp->ea == ea && stamp->bytes == bytes && clean &&
        clean(ea, bytes, stamp->epoch);
}

static inline int rsx_tex_watch_publish(rsx_tex_watch_stamp* resident,
    const rsx_tex_watch_stamp* pending, uint32_t ea, uint32_t bytes,
    rsx_tex_watch_clean_fn clean)
{
    rsx_tex_watch_clear(resident);
    if (!rsx_tex_watch_clean(pending, ea, bytes, clean)) return 0;
    *resident = *pending;
    return 1;
}

/* Shadow observations NEVER select a texture. A clean claim that disagrees
 * with the legacy checksum is either a concurrent write or a watch failure;
 * distinguish those by rechecking the epoch and discard the suspect stamp. */
typedef enum {
    RSX_TEX_WATCH_UNTRACKED,
    RSX_TEX_WATCH_DIRTY,
    RSX_TEX_WATCH_CLEAN
} rsx_tex_watch_observation;

static inline rsx_tex_watch_observation rsx_tex_watch_observe(
    rsx_tex_watch_stamp* stamp, uint32_t ea, uint32_t bytes, rsx_tex_watch_clean_fn clean)
{
    if (!stamp->epoch) return RSX_TEX_WATCH_UNTRACKED;
    if (rsx_tex_watch_clean(stamp, ea, bytes, clean)) return RSX_TEX_WATCH_CLEAN;
    rsx_tex_watch_clear(stamp);
    return RSX_TEX_WATCH_DIRTY;
}
/* Qualified reuse is opt-in and audited. The caller must first observe a
 * clean epoch for this exact resident range. A mismatch disables reuse for
 * the backend; stamps are never promoted by a sparse checksum hit alone. */
#define RSX_TEX_WATCH_QUALIFY 8u
#define RSX_TEX_WATCH_SKIP_LIMIT 15u
static inline int rsx_tex_watch_try_skip(rsx_tex_watch_stamp* stamp, int enabled,
    int failed, rsx_tex_watch_observation observation)
{
    if (!enabled || failed || observation != RSX_TEX_WATCH_CLEAN ||
        stamp->agreements < RSX_TEX_WATCH_QUALIFY ||
        stamp->skips >= RSX_TEX_WATCH_SKIP_LIMIT) return 0;
    ++stamp->skips;
    return 1;
}

static inline void rsx_tex_watch_agree(rsx_tex_watch_stamp* stamp)
{
    if (stamp->agreements < RSX_TEX_WATCH_QUALIFY) ++stamp->agreements;
    stamp->skips = 0;
}
#endif
