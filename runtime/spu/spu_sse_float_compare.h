#ifndef PS3RECOMP_SPU_SSE_FLOAT_COMPARE_H
#define PS3RECOMP_SPU_SSE_FLOAT_COMPARE_H
#include <emmintrin.h>

/* SPU extended single: exponent zero represents zero regardless of sign
 * or fraction. Every nonzero magnitude, including exponent 255, orders
 * by its unsigned magnitude bits. No host floating arithmetic is used. */
static inline __m128i spu_sse_cmp_mag(__m128i x)
{
    const __m128i mag = _mm_and_si128(x, _mm_set1_epi32(0x7fffffff));
    return _mm_and_si128(mag, _mm_cmpgt_epi32(mag, _mm_set1_epi32(0x007fffff)));
}
static inline __m128i spu_sse_cmp_bits(__m128i x)
{
    const __m128i mag = _mm_and_si128(x, _mm_set1_epi32(0x7fffffff));
    return _mm_and_si128(x, _mm_cmpgt_epi32(mag, _mm_set1_epi32(0x007fffff)));
}
static inline __m128i spu_sse_cmp_order(__m128i x)
{
    const __m128i mag = _mm_and_si128(x, _mm_set1_epi32(0x7fffffff));
    const __m128i nonzero = _mm_cmpgt_epi32(mag, _mm_set1_epi32(0x007fffff));
    /* Complement the magnitude of negative numbers, keeping the sign bit.
     * This is a signed order-preserving key, not the old numeric +/-mag. */
    const __m128i flip = _mm_srli_epi32(_mm_srai_epi32(x, 31), 1);
    return _mm_and_si128(_mm_xor_si128(x, flip), nonzero);
}
static inline __m128i spu_sse_fceq(__m128i a, __m128i b)
{
    return _mm_cmpeq_epi32(spu_sse_cmp_bits(a), spu_sse_cmp_bits(b));
}
static inline __m128i spu_sse_fcgt(__m128i a, __m128i b)
{
    return _mm_cmpgt_epi32(spu_sse_cmp_order(a), spu_sse_cmp_order(b));
}
static inline __m128i spu_sse_fcmeq(__m128i a, __m128i b)
{
    return _mm_cmpeq_epi32(spu_sse_cmp_mag(a), spu_sse_cmp_mag(b));
}
static inline __m128i spu_sse_fcmgt(__m128i a, __m128i b)
{
    return _mm_cmpgt_epi32(spu_sse_cmp_mag(a), spu_sse_cmp_mag(b));
}
#endif
