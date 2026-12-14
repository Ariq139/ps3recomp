#ifndef PS3RECOMP_SPU_AVX2_FLOAT_MUL_H
#define PS3RECOMP_SPU_AVX2_FLOAT_MUL_H
#include <immintrin.h>

/* SPU FM, all four lanes, exact integer arithmetic. A nonzero operand
 * has a 24-bit significand and a biased exponent in 1..255. The exact
 * 48-bit product has its top bit at 46 or 47. First discard 23 low bits,
 * then use the remaining bit 24 to normalize and adjust the exponent.
 * The extra truncation (when needed) discards exactly one more bit.
 * No IEEE NaN/Inf interpretation, host rounding or scalar fixup. */
static inline __m128i spu_avx2_fm_exact(__m128i a, __m128i b)
{
    const __m128i frac = _mm_set1_epi32(0x7fffff);
    const __m128i hidden = _mm_set1_epi32(0x800000);
    const __m128i ex = _mm_and_si128(_mm_srli_epi32(a,23), _mm_set1_epi32(255));
    const __m128i ey = _mm_and_si128(_mm_srli_epi32(b,23), _mm_set1_epi32(255));
    const __m128i zero = _mm_or_si128(_mm_cmpeq_epi32(ex,_mm_setzero_si128()),
                                      _mm_cmpeq_epi32(ey,_mm_setzero_si128()));
    const __m256i p = _mm256_mul_epu32(
        _mm256_cvtepu32_epi64(_mm_or_si128(_mm_and_si128(a,frac),hidden)),
        _mm256_cvtepu32_epi64(_mm_or_si128(_mm_and_si128(b,frac),hidden)));
    const __m128i sig = _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(
        _mm256_srli_epi64(p,23), _mm256_setr_epi32(0,2,4,6,0,2,4,6)));
    const __m128i norm = _mm_srli_epi32(sig,24);
    const __m128i biased = _mm_add_epi32(_mm_add_epi32(ex,ey),
                                        _mm_sub_epi32(norm,_mm_set1_epi32(127)));
    const __m128i mantissa = _mm_and_si128(_mm_srlv_epi32(sig,norm),frac);
    const __m128i sign = _mm_and_si128(_mm_xor_si128(a,b),_mm_set1_epi32((int)0x80000000u));
    __m128i mag = _mm_or_si128(_mm_slli_epi32(biased,23),mantissa);
    mag = _mm_blendv_epi8(mag,_mm_set1_epi32(0x7fffffff),
                          _mm_cmpgt_epi32(biased,_mm_set1_epi32(255)));
    return _mm_andnot_si128(_mm_or_si128(zero,_mm_cmpgt_epi32(_mm_set1_epi32(1),biased)),
                           _mm_or_si128(sign,mag));
}
#endif
