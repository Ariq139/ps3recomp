#ifndef PS3RECOMP_SPU_AVX2_FMA_EXTENDED_H
#define PS3RECOMP_SPU_AVX2_FMA_EXTENDED_H
#include <immintrin.h>
#include "spu_avx2_float_pack.h"

/* Exact widening of all SPU single encodings. Exponent 0 is +0, and
 * exponent 255 is finite. Construct binary64 bits instead of converting
 * host float NaN/Inf/denormals. The product has at most 48 significant
 * bits; all nonzero products and sums fit the binary64 exponent range. */
static inline __m256d spu_avx2_widen_spu(__m128i x)
{
    const __m256i w = _mm256_cvtepi32_epi64(x);
    const __m256i mag = _mm256_and_si256(_mm256_slli_epi64(w,29),
        _mm256_set1_epi64x(0x7fffffffULL<<29));
    const __m256i sign = _mm256_and_si256(w,_mm256_set1_epi64x((long long)0x8000000000000000ULL));
    const __m256i nz = _mm256_cmpgt_epi64(mag,_mm256_set1_epi64x(0x7fffffULL<<29));
    return _mm256_castsi256_pd(_mm256_and_si256(nz,_mm256_or_si256(sign,
        _mm256_add_epi64(mag,_mm256_set1_epi64x(896ULL<<52)))));
}
static __attribute__((noinline,cold,unused)) __m128i spu_avx2_fma_extended(__m128i a,__m128i b,__m128i c)
{
    const __m128i expmask=_mm_set1_epi32(0x7f800000);
    const __m128i zero = _mm_or_si128(
        _mm_cmpeq_epi32(_mm_and_si128(a,expmask),_mm_setzero_si128()),
        _mm_cmpeq_epi32(_mm_and_si128(b,expmask),_mm_setzero_si128()));
    if (_mm_movemask_ps(_mm_castsi128_ps(zero)) == 15)
        return _mm_andnot_si128(_mm_cmpeq_epi32(_mm_and_si128(c,expmask),_mm_setzero_si128()),c);
    const __m256d p = _mm256_mul_pd(spu_avx2_widen_spu(a),spu_avx2_widen_spu(b));
    __m128i ok;
    return spu_avx2_pack_fma(p,spu_avx2_widen_spu(c),&ok);
}
/* Admission accepts ordinary binary32 values and either signed zero.
 * Finite SPU operands widen exactly; 48-bit products and their sums
 * cannot overflow binary64, so the packer's finite check is redundant. */
static inline __m128i spu_avx2_fma_plain0(__m128i x)
{
    const __m128i mag = _mm_and_si128(x,_mm_set1_epi32(0x7fffffff));
    return _mm_or_si128(_mm_and_si128(_mm_cmpgt_epi32(mag,_mm_set1_epi32(0x7fffff)),
        _mm_cmpgt_epi32(_mm_set1_epi32(0x7f800000),mag)),
        _mm_cmpeq_epi32(mag,_mm_setzero_si128()));
}
static inline __attribute__((always_inline)) __m128i spu_avx2_fma_full(__m128i a,__m128i b,__m128i c)
{
    const __m128i pre = _mm_and_si128(_mm_and_si128(spu_avx2_fma_plain0(a),
        spu_avx2_fma_plain0(b)),spu_avx2_fma_plain0(c));
    if (_mm_movemask_ps(_mm_castsi128_ps(pre)) != 15)
        return spu_avx2_fma_extended(a,b,c);
    const __m256d p = _mm256_mul_pd(_mm256_cvtps_pd(_mm_castsi128_ps(a)),
                                  _mm256_cvtps_pd(_mm_castsi128_ps(b)));
    __m128i ok;
    return spu_avx2_pack_fma(p,_mm256_cvtps_pd(_mm_castsi128_ps(c)),&ok);
}
#endif
