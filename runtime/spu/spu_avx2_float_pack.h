#ifndef PS3RECOMP_SPU_AVX2_FLOAT_PACK_H
#define PS3RECOMP_SPU_AVX2_FLOAT_PACK_H
#include <immintrin.h>

/* Pack a binary64 result into the SPU single format, truncating magnitude.
 * The caller must still prove the operands and arithmetic valid, including
 * any FMA rounding-boundary check. Nonfinite lanes are marked invalid.
 * Every finite exponent is handled: below 2^-126 -> +0, at/above 2^129
 * -> signed saturation, and the exponent-255 binade remains ordinary. */
static inline __m128i spu_avx2_pack_narrow(__m256i u)
{
    return _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(u,
        _mm256_setr_epi32(0,2,4,6,0,2,4,6)));
}
static inline __m128i spu_avx2_pack_float(__m256d d, __m128i* ok)
{
    const __m256i u = _mm256_castpd_si256(d);
    const __m128i high = spu_avx2_pack_narrow(_mm256_srli_epi64(u,32));
    const __m128i signmask = _mm_set1_epi32((int)0x80000000u);
    const __m128i abs_hi = _mm_andnot_si128(signmask,high);
    const __m128i sign = _mm_and_si128(signmask,high);
    const __m128i mag = _mm_andnot_si128(signmask,_mm_sub_epi32(
        spu_avx2_pack_narrow(_mm256_srli_epi64(u,29)),
        _mm_set1_epi32((int)(896u<<23))));
    const __m128i overflow = _mm_cmpgt_epi32(abs_hi,_mm_set1_epi32(0x47ffffff));
    const __m128i underflow = _mm_cmpgt_epi32(_mm_set1_epi32(0x38100000),abs_hi);
    *ok = _mm_cmpgt_epi32(_mm_set1_epi32(0x7ff00000),abs_hi);
    return _mm_andnot_si128(underflow,_mm_or_si128(sign,
        _mm_blendv_epi8(mag,_mm_set1_epi32(0x7fffffff),overflow)));
}
/* Correct a rounded sum only on a binary32 truncation boundary. With
 * finite SPU normal/zero operands, the product is exact in binary64 and
 * the sum cannot overflow/underflow binary64. Subtracting the larger
 * magnitude operand from the rounded sum is exact (Sterbenz, or exact
 * cancellation). Compare with the smaller operand in the sum's sign
 * direction; if rounded away from zero, step one binary64 ULP toward zero.
 * This removes the scalar fallback for inexact boundaries in every host
 * rounding mode. Caller still rejects nonordinary input encodings. */
static inline __m128i spu_avx2_pack_fma(__m256d p, __m256d z, __m128i* ok)
{
    const __m256d sum = _mm256_add_pd(p,z);
    __m256i u = _mm256_castpd_si256(sum);
    const __m256i boundary = _mm256_cmpeq_epi64(
        _mm256_and_si256(u,_mm256_set1_epi64x(0x1fffffff)),_mm256_setzero_si256());
    if (_mm256_movemask_pd(_mm256_castsi256_pd(boundary))) {
        const __m256d signmask = _mm256_set1_pd(-0.0);
        const __m256d sign = _mm256_and_pd(sum,signmask);
        const __m256d pbig = _mm256_cmp_pd(_mm256_andnot_pd(signmask,p),
                                           _mm256_andnot_pd(signmask,z),_CMP_GE_OQ);
        const __m256d big = _mm256_blendv_pd(z,p,pbig);
        const __m256d small = _mm256_blendv_pd(p,z,pbig);
        const __m256d away = _mm256_cmp_pd(_mm256_xor_pd(_mm256_sub_pd(sum,big),sign),
                                           _mm256_xor_pd(small,sign),_CMP_GT_OQ);
        u = _mm256_add_epi64(u,_mm256_and_si256(boundary,_mm256_castpd_si256(away)));
    }
    return spu_avx2_pack_float(_mm256_castsi256_pd(u),ok);
}
#endif
