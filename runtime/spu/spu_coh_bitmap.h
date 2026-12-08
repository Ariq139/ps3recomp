/*
 * ps3recomp - the SPU reserved-line bitmap, for inline store paths
 *
 * Every guest store asks whether an SPU has reserved its 128-byte line
 * (spu_coherency.h). The PPU store paths test the bitmap here, inline, rather
 * than through a call into spu_coherency.c.
 *
 * g_spu_coh_bits is NULL until an SPU reserves its first line, so a title that
 * runs no SPU code pays one load and branch per store. It is one merged
 * definition per program (selectany / weak): a target that links the store
 * paths without spu_coherency.c, such as the PPU loader fixtures, sees NULL
 * and never a reserved line.
 */

#ifndef SPU_COH_BITMAP_H
#define SPU_COH_BITMAP_H

#include <stdint.h>

/* selectany (a COMDAT "any": one definition kept, every object sees the same
 * variable) under MSVC and MinGW. MinGW's weak definition is a PE weak external
 * whose default is a per-object `.weak.<name>.<object>` symbol; linking C++
 * objects that reach it through the .refptr indirection ended with the symbol
 * undefined. */
#if defined(_MSC_VER) || defined(__MINGW32__)
#  define SPU_COH_SHARED __declspec(selectany)
#else
#  define SPU_COH_SHARED __attribute__((weak))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SPU_COH_LINE_SHIFT  7   /* 128-byte lines */

/* Atomically add one reservation bit without clobbering a different bit set
 * concurrently in the same byte. The CAS loop avoids a write when this bit
 * is already present, which keeps the repeated-reservation fast path read
 * only. */
static inline void spu_coh_bitmap_mark_bit(unsigned char* byte, unsigned char bit)
{
    unsigned char old = __atomic_load_n(byte, __ATOMIC_RELAXED);
    while (!(old & bit) &&
           !__atomic_compare_exchange_n(byte, &old, (unsigned char)(old | bit),
                                        1, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
    }
}

/* One bit per line over the 32-bit guest address space; spu_coherency.c
 * publishes it on the first reservation and only ever sets bits. */
SPU_COH_SHARED const unsigned char* g_spu_coh_bits = 0;

/* One summary bit per 64 leaf bytes (64 KiB of guest memory).
 * The optional summary is permanently paired with its owning bitmap.
 * Fixtures or other bitmap publishers without a summary use the old scan.
 * All writes are byte-sized atomics, just as for the leaves. */
#define SPU_COH_SUMMARY_SHIFT 6u
#define SPU_COH_SUMMARY_BYTES (1u << (32 - SPU_COH_LINE_SHIFT - 3 - SPU_COH_SUMMARY_SHIFT - 3))
typedef struct spu_coh_summary {
    const unsigned char* owner;
    unsigned char groups[SPU_COH_SUMMARY_BYTES];
    /* One byte per 64 KiB coarse group: bit per 8 KiB subgroup. */
    unsigned char subgroups[SPU_COH_SUMMARY_BYTES * 8u];
} spu_coh_summary;
SPU_COH_SHARED const spu_coh_summary* g_spu_coh_summary = 0;

/* Summary BEFORE leaf: a concurrent scan may inspect an empty group, but
 * may never skip a group whose leaf publication it has synchronized with.
 * Both levels are monotonic for the lifetime of a published bitmap. */
static inline void spu_coh_bitmap_mark_indexed(unsigned char* bitmap,
                                               spu_coh_summary* summary,
                                               uint32_t line)
{
    const uint32_t b = line >> 3;
    const unsigned char bit = (unsigned char)(1u << (line & 7u));
    if (__atomic_load_n(&bitmap[b], __ATOMIC_RELAXED) & bit) return;
    if (summary) {
        const uint32_t group = b >> SPU_COH_SUMMARY_SHIFT;
        spu_coh_bitmap_mark_bit(&summary->groups[group >> 3],
                                 (unsigned char)(1u << (group & 7u)));
        spu_coh_bitmap_mark_bit(&summary->subgroups[group],
                                 (unsigned char)(1u << ((b >> 3) & 7u)));
    }
    spu_coh_bitmap_mark_bit(&bitmap[b], bit);
}

static inline int spu_coh_line_reserved(uint32_t addr)
{
    const unsigned char* bits = __atomic_load_n(&g_spu_coh_bits, __ATOMIC_ACQUIRE);
    if (!bits) return 0;
    const uint32_t line = addr >> SPU_COH_LINE_SHIFT;
    return (__atomic_load_n(&bits[line >> 3], __ATOMIC_ACQUIRE) >> (line & 7)) & 1;
}

/* First marked line intersecting the inclusive guest address range.
 * UINT32_MAX is not a line-aligned address, so it is an unambiguous sentinel.
 * Match the byte-sized atomic stores in spu_coherency.c: casting to a wider
 * word would overlap separately published atomic objects. Marks never clear.
 * A caller must scan again after an unlocked guest write, not reuse a result
 * from before the write. */
static inline uint32_t spu_coh_next_reserved(uint32_t first, uint32_t last)
{
    if (first > last) return UINT32_MAX;
    const unsigned char* bits = __atomic_load_n(&g_spu_coh_bits, __ATOMIC_ACQUIRE);
    if (!bits) return UINT32_MAX;
    const uint32_t lo = first >> SPU_COH_LINE_SHIFT;
    const uint32_t hi = last >> SPU_COH_LINE_SHIFT;
    const uint32_t b0 = lo >> 3, b1 = hi >> 3;
    const spu_coh_summary* summary = __atomic_load_n(&g_spu_coh_summary, __ATOMIC_ACQUIRE);
    if (!summary || summary->owner != bits) {
        for (uint32_t b = b0; b <= b1; ++b) {
            unsigned marked = __atomic_load_n(&bits[b], __ATOMIC_ACQUIRE);
            if (b == b0) marked &= 0xFFu << (lo & 7u);
            if (b == b1) marked &= 0xFFu >> (7u - (hi & 7u));
            if (marked)
                return ((b << 3) + (uint32_t)__builtin_ctz(marked)) << SPU_COH_LINE_SHIFT;
        }
        return UINT32_MAX;
    }
    uint32_t b = b0;
    while (b <= b1) {
        const uint32_t group = b >> SPU_COH_SUMMARY_SHIFT;
        const uint32_t summary_byte = group >> 3;
        const unsigned marked_groups =
            (unsigned)__atomic_load_n(&summary->groups[summary_byte], __ATOMIC_ACQUIRE) &
            (0xFFu << (group & 7u));
        if (!marked_groups) {
            b = (summary_byte + 1u) << (SPU_COH_SUMMARY_SHIFT + 3u);
            continue;
        }
        const uint32_t next_group = (summary_byte << 3) + (uint32_t)__builtin_ctz(marked_groups);
        const uint32_t group_start = next_group << SPU_COH_SUMMARY_SHIFT;
        if (b < group_start) b = group_start;
        const uint32_t group_end = group_start + (1u << SPU_COH_SUMMARY_SHIFT);
        while (b < group_end && b <= b1) {
            const unsigned sub = (unsigned)__atomic_load_n(
                &summary->subgroups[next_group], __ATOMIC_ACQUIRE) &
                (0xffu << ((b >> 3) & 7u));
            if (!sub) { b = group_end; break; }
            const uint32_t start = group_start + 8u*(uint32_t)__builtin_ctz(sub);
            if (b < start) b = start;
            const uint32_t end = start + 8u;
            for (; b < end && b <= b1; ++b) {
                unsigned marked = __atomic_load_n(&bits[b], __ATOMIC_ACQUIRE);
                if (b == b0) marked &= 0xFFu << (lo & 7u);
                if (b == b1) marked &= 0xFFu >> (7u - (hi & 7u));
                if (marked)
                    return ((b << 3) + (uint32_t)__builtin_ctz(marked)) << SPU_COH_LINE_SHIFT;
            }
        }
    }
    return UINT32_MAX;
}

#ifdef __cplusplus
}
#endif

#endif /* SPU_COH_BITMAP_H */
