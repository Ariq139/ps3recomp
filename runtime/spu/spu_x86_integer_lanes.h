#ifndef PS3RECOMP_SPU_X86_INTEGER_LANES_H
#define PS3RECOMP_SPU_X86_INTEGER_LANES_H
#include <stdint.h>
#include <smmintrin.h>

/* SPU words are stored in architectural order even on little-endian
 * hosts. Carry between adjacent 32-bit lanes instead of extracting and
 * reconstructing two 64-bit halves. A count of 32 produces zero in the
 * SIMD carry shift; count zero needs no scalar special case. */
static inline __m128i spu_x86_quad_left(__m128i a,uint32_t count)
{
    const unsigned n=count&7u;
    return _mm_or_si128(_mm_sll_epi32(a,_mm_cvtsi32_si128((int)n)),
        _mm_srl_epi32(_mm_srli_si128(a,4),_mm_cvtsi32_si128((int)(32u-n))));
}
static inline __m128i spu_x86_quad_rotate(__m128i a,uint32_t count)
{
    const unsigned n=count&7u;
    return _mm_or_si128(_mm_sll_epi32(a,_mm_cvtsi32_si128((int)n)),
        _mm_srl_epi32(_mm_shuffle_epi32(a,_MM_SHUFFLE(0,3,2,1)),_mm_cvtsi32_si128((int)(32u-n))));
}
static inline __m128i spu_x86_quad_right(__m128i a,uint32_t count)
{
    const unsigned n=count&7u;
    return _mm_or_si128(_mm_srl_epi32(a,_mm_cvtsi32_si128((int)n)),
        _mm_sll_epi32(_mm_slli_si128(a,4),_mm_cvtsi32_si128((int)(32u-n))));
}
/* Four CLZ results without scalar lane extraction. Converting either
 * the upper 24 bits or (if those are zero) the original low byte to
 * float is exact under every rounding mode. The exponent gives the
 * highest set bit; zero is clamped to the architectural count 32. */
static inline __m128i spu_x86_clz(__m128i a)
{
    const __m128i hi=_mm_srli_epi32(a,8);
    const __m128i small=_mm_cmpeq_epi32(hi,_mm_setzero_si128());
    const __m128i exact=_mm_blendv_epi8(hi,a,small);
    const __m128i exp=_mm_srli_epi32(_mm_castps_si128(_mm_cvtepi32_ps(exact)),23);
    const __m128i top=_mm_add_epi32(exp,_mm_andnot_si128(small,_mm_set1_epi32(8)));
    return _mm_min_epu32(_mm_sub_epi32(_mm_set1_epi32(158),top),_mm_set1_epi32(32));
}
#endif
