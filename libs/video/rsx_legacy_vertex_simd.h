#ifndef PS3RECOMP_RSX_LEGACY_VERTEX_SIMD_H
#define PS3RECOMP_RSX_LEGACY_VERTEX_SIMD_H
#include <stdint.h>
#include <string.h>

/* Legacy vertex fetch has different S1 and half-subnormal rules from the
 * register-file renderer. Only use exact-width loads and preserve its
 * scalar formulas. Unknown types and half subnormals retain scalar decode. */
#if !defined(RSX_NO_SIMD) && !defined(__FAST_MATH__) && defined(__SSE2__)
#include <emmintrin.h>
#define RSX_LEGACY_VERTEX_SIMD 1
static inline int rsx_legacy_decode_simd(unsigned type, unsigned n,
        const uint8_t* src, float out[4])
{
    if (n < 1u || n > 4u) return 0;
    const unsigned width = type == 2 ? 4u :
        (type == 1 || type == 3 || type == 5) ? 2u :
        (type == 4 || type == 7) ? 1u : 0u;
    if (!width) return 0;
    __m128i v = _mm_setzero_si128();
    memcpy(&v, src, n * width);
    const __m128i zero = _mm_setzero_si128();
    __m128 result;
    if (width == 4u) {
        v = _mm_or_si128(_mm_slli_epi16(v,8),_mm_srli_epi16(v,8));
        v = _mm_or_si128(_mm_slli_epi32(v,16),_mm_srli_epi32(v,16));
        result = _mm_castsi128_ps(v);
    } else if (width == 2u) {
        v = _mm_or_si128(_mm_slli_epi16(v,8),_mm_srli_epi16(v,8));
        if (type == 3u) {
            const __m128i h = _mm_unpacklo_epi16(v,zero);
            const __m128i exp = _mm_and_si128(h,_mm_set1_epi32(0x7c00));
            const __m128i mant = _mm_and_si128(h,_mm_set1_epi32(0x03ff));
            const __m128i is_zero_exp = _mm_cmpeq_epi32(exp,zero);
            if (_mm_movemask_epi8(_mm_andnot_si128(_mm_cmpeq_epi32(mant,zero),is_zero_exp)))
                return 0; /* scalar path retains nonzero half subnormals */
            const __m128i is_special = _mm_cmpeq_epi32(exp,_mm_set1_epi32(0x7c00));
            const __m128i sign = _mm_slli_epi32(_mm_and_si128(h,_mm_set1_epi32(0x8000)),16);
            const __m128i normal = _mm_add_epi32(_mm_slli_epi32(exp,13),_mm_set1_epi32(112u<<23));
            const __m128i exponent = _mm_or_si128(
                _mm_andnot_si128(_mm_or_si128(is_zero_exp,is_special),normal),
                _mm_and_si128(is_special,_mm_set1_epi32(0x7f800000)));
            result = _mm_castsi128_ps(_mm_or_si128(sign,_mm_or_si128(exponent,_mm_slli_epi32(mant,13))));
        } else {
            const __m128i signed_words = _mm_unpacklo_epi16(v,_mm_srai_epi16(v,15));
            result = _mm_cvtepi32_ps(signed_words);
            if (type == 1u)
                result = _mm_div_ps(_mm_add_ps(result,_mm_set1_ps(0.5f)),_mm_set1_ps(32767.5f));
        }
    } else {
        v = _mm_unpacklo_epi16(_mm_unpacklo_epi8(v,zero),zero);
        result = _mm_cvtepi32_ps(v);
        if (type == 4u) result = _mm_div_ps(result,_mm_set1_ps(255.0f));
    }
    const __m128 mask = _mm_castsi128_ps(_mm_cmpgt_epi32(_mm_set1_epi32((int)n),_mm_setr_epi32(0,1,2,3)));
    result = _mm_or_ps(_mm_and_ps(mask,result),_mm_andnot_ps(mask,_mm_setr_ps(0,0,0,1)));
    memcpy(out,&result,16);
    return 1;
}
#else
static inline int rsx_legacy_decode_simd(unsigned type, unsigned n,
        const uint8_t* src, float out[4])
{
    (void)type; (void)n; (void)src; (void)out;
    return 0;
}
#endif
#endif
