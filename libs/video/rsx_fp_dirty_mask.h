#ifndef PS3RECOMP_RSX_FP_DIRTY_MASK_H
#define PS3RECOMP_RSX_FP_DIRTY_MASK_H
#include <stdint.h>

/* Bounded 4 KiB FP metadata permits at most 128 inline vec4s. Keep a
 * compact secondary index of the existing dirty bytes for sparse decode. */
#define RSX_FP_DIRTY_MASK_WORDS 4u
#define RSX_FP_DIRTY_MASK_CAPACITY (RSX_FP_DIRTY_MASK_WORDS * 32u)
typedef struct { uint32_t words[RSX_FP_DIRTY_MASK_WORDS]; } rsx_fp_dirty_mask;

static inline void rsx_fp_dirty_mask_mark_all(rsx_fp_dirty_mask* mask, uint32_t count)
{
    for (unsigned w = 0; w < RSX_FP_DIRTY_MASK_WORDS; ++w) {
        const uint32_t base = w * 32u;
        const uint32_t n = count > base ? count - base : 0;
        mask->words[w] = n >= 32u ? UINT32_MAX : (UINT32_C(1) << n) - 1u;
    }
}

static inline void rsx_fp_dirty_mask_mark(rsx_fp_dirty_mask* mask, uint32_t index)
{
    mask->words[index >> 5] |= UINT32_C(1) << (index & 31u);
}

/* Caller supplies a nonzero word. Visit set indices in ascending order, as
 * the original dirty-byte scan does. */
static inline unsigned rsx_fp_dirty_mask_first(uint32_t word)
{
#if defined(__GNUC__) || defined(__clang__)
    return (unsigned)__builtin_ctz(word);
#else
    unsigned bit = 0;
    while (!(word & 1u)) { word >>= 1; ++bit; }
    return bit;
#endif
}
#endif
