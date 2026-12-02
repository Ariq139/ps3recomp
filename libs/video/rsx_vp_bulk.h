#ifndef PS3RECOMP_RSX_VP_BULK_H
#define PS3RECOMP_RSX_VP_BULK_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "rsx_vp_generation.h"
#if !defined(RSX_VP_BULK_FORCE_SCALAR) && (defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#include <emmintrin.h>
#define RSX_VP_BULK_SSE2 1
#else
#define RSX_VP_BULK_SSE2 0
#endif

/* Source and destination are disjoint. Store little-endian words without
 * floating point conversion; compare mode skips unchanged microcode stores. */
static inline int rsx_vp_bulk_words(uint8_t* dst, const uint8_t* src,
                                    uint32_t words, int compare)
{
    uint32_t i = 0;
    int changed = 0;
#if RSX_VP_BULK_SSE2
    for (; words - i >= 4; i += 4) {
        __m128i v = _mm_loadu_si128((const __m128i*)(src + i * 4u));
        v = _mm_or_si128(_mm_slli_epi16(v, 8), _mm_srli_epi16(v, 8));
        v = _mm_or_si128(_mm_slli_epi32(v, 16), _mm_srli_epi32(v, 16));
        if (compare) {
            const __m128i old = _mm_loadu_si128((const __m128i*)(dst + i * 4u));
            if (_mm_movemask_epi8(_mm_cmpeq_epi8(old, v)) == 0xffff) continue;
            changed = 1;
        }
        _mm_storeu_si128((__m128i*)(dst + i * 4u), v);
    }
#endif
    for (; i < words; ++i) {
        const uint8_t* s = src + i * 4u;
        uint8_t* d = dst + i * 4u;
        const uint8_t word[4] = {s[3], s[2], s[1], s[0]};
        if (compare) {
            if (!memcmp(d, word, 4)) continue;
            changed = 1;
        }
        memcpy(d, word, 4);
    }
    return changed;
}

/* Return 0 for states outside the bounded bulk contract. Clipped writes
 * leave the cursor at the same last writable word as the scalar handler. */
static inline int rsx_vp_bulk_ucode_tracked(uint8_t* dst, uint32_t capacity,
    uint32_t* cursor, uint32_t* high_water, int* dirty,
    const uint8_t* src, uint32_t words, rsx_vp_generation* generation)
{
    if (words > 32u || *cursor > capacity) return 0;
    uint32_t n = (capacity - *cursor) / 4u;
    if (n > words) n = words;
    if (!n) return 1;
    if (rsx_vp_bulk_words(dst + *cursor, src, n, 1)) {
        rsx_vp_generation_mark(generation,*cursor,n*4u);
        *dirty = 1;
    }
    *cursor += n * 4u;
    if (*cursor > *high_water) { *high_water = *cursor; *dirty = 1; }
    return 1;
}

static inline int rsx_vp_bulk_ucode(uint8_t* dst, uint32_t capacity,
    uint32_t* cursor, uint32_t* high_water, int* dirty,
    const uint8_t* src, uint32_t words)
{
    return rsx_vp_bulk_ucode_tracked(dst,capacity,cursor,high_water,dirty,src,words,NULL);
}

/* Preserve LOAD (no implicit advance), lane order, partial last vec4, and
 * the scalar dirty interval even if all written values were unchanged.
 * Malformed load values that wrap u32 slot arithmetic use the old handler. */
static inline int rsx_vp_bulk_constants(uint8_t* bank, uint32_t slots,
    uint32_t load, uint32_t reg, uint32_t words, const uint8_t* src,
    uint32_t* lo, uint32_t* hi, int* dirty)
{
    if (!words) return 1;
    if (reg >= 32u || words > 32u - reg ||
        load > UINT32_MAX - ((reg + words - 1u) / 4u)) return 0;
    const uint64_t start = (uint64_t)load * 4u + reg;
    const uint64_t limit = (uint64_t)slots * 4u;
    if (start >= limit) return 1;
    uint32_t n = words;
    if (limit - start < n) n = (uint32_t)(limit - start);
    rsx_vp_bulk_words(bank + (size_t)start * 4u, src, n, 0);
    const uint32_t first = (uint32_t)(start / 4u);
    const uint32_t last = (uint32_t)((start + n - 1u) / 4u);
    if (!*dirty) { *lo = first; *hi = last; *dirty = 1; }
    else { if (first < *lo) *lo = first; if (last > *hi) *hi = last; }
    return 1;
}
#endif
