#ifndef PS3RECOMP_SPU_AVX2_FLOAT_ADD_H
#define PS3RECOMP_SPU_AVX2_FLOAT_ADD_H
#include <immintrin.h>
#include <stdint.h>

/* SPU single addition: sort the magnitudes, align the smaller term as a
 * signed fixed-point value, and truncate the magnitude once. Six extra
 * bits fit a pair of 24-bit significands and their carry below 2^31.
 * An arithmetic right shift rounds a negative term DOWN, preserving the
 * borrow from any discarded nonzero bits. At gaps <= 6 the alignment is
 * exact. At larger gaps cancellation can normalize left by at most one
 * bit. The exact signed sum is floored at the fixed-point unit,
 * finer than either possible output quantum, so truncation is unchanged. */
static inline __m128i spu_avx2_fa_exact(__m128i x, __m128i y)
{
    const __m128i zero = _mm_setzero_si128();
    const __m128i signmask = _mm_set1_epi32((int)0x80000000u);
    const __m128i ax = _mm_andnot_si128(signmask,x), ay = _mm_andnot_si128(signmask,y);
    const __m128i big = _mm_max_epi32(ax,ay), small = _mm_min_epi32(ax,ay);
    const __m128i select = _mm_cmpgt_epi32(ay,ax);
    const __m128i sign = _mm_and_si128(signmask,_mm_blendv_epi8(x,y,select));
    const __m128i neg = _mm_srai_epi32(_mm_xor_si128(x,y),31);
    const __m128i eb = _mm_srli_epi32(big,23), es = _mm_srli_epi32(small,23);
    const __m128i fracmask = _mm_set1_epi32(0x7fffff), hidden = _mm_set1_epi32(0x20000000);
    const __m128i mb = _mm_or_si128(hidden,_mm_slli_epi32(_mm_and_si128(big,fracmask),6));
    const __m128i ms = _mm_andnot_si128(_mm_cmpeq_epi32(es,zero),
        _mm_or_si128(hidden,_mm_slli_epi32(_mm_and_si128(small,fracmask),6)));
    const __m128i term = _mm_sub_epi32(_mm_xor_si128(ms,neg),neg);
    const __m128i sum = _mm_add_epi32(mb,_mm_srav_epi32(term,_mm_sub_epi32(eb,es)));
    /* The upper part is a multiple of 128 with at most 24 significant
     * bits. If it is zero use the low part instead. Conversion to IEEE
     * float is exact in every rounding mode and does not raise inexact.
     * Keep the original magnitude for the significand. No FP operation
     * on guest floating encodings. */
    const __m128i exact = _mm_max_epi32(_mm_and_si128(sum,_mm_set1_epi32(-128)),
                                        _mm_and_si128(sum,_mm_set1_epi32(127)));
    const __m128i top = _mm_srli_epi32(_mm_castps_si128(_mm_cvtepi32_ps(exact)),23);
    const __m128i norm = _mm_sllv_epi32(sum,_mm_sub_epi32(_mm_set1_epi32(157),top));
    const __m128i e = _mm_add_epi32(eb,_mm_sub_epi32(top,_mm_set1_epi32(156)));
    const __m128i mag = _mm_add_epi32(_mm_slli_epi32(_mm_sub_epi32(e,_mm_set1_epi32(1)),23),
                                     _mm_srli_epi32(norm,7));
    const __m128i sat = _mm_min_epu32(mag,_mm_set1_epi32(0x7fffffff));
    const __m128i clear = _mm_or_si128(_mm_or_si128(_mm_cmpeq_epi32(eb,zero),_mm_cmpeq_epi32(sum,zero)),
        _mm_cmpgt_epi32(_mm_set1_epi32(1),e));
    return _mm_andnot_si128(clear,_mm_or_si128(sign,sat));
}
#endif
