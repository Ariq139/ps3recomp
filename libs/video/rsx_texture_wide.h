#ifndef PS3RECOMP_RSX_TEXTURE_WIDE_H
#define PS3RECOMP_RSX_TEXTURE_WIDE_H
#include "rsx_texture_simd.h"
#include <stddef.h>
#include <string.h>
#if RSX_TEXTURE_SSE2
static inline __m128i rsx_wide_swap16(__m128i v)
{
    return _mm_or_si128(_mm_slli_epi16(v, 8), _mm_srli_epi16(v, 8));
}
static inline __m128i rsx_wide_swap32(__m128i v)
{
    v = rsx_wide_swap16(v);
    return _mm_or_si128(_mm_slli_epi32(v, 16), _mm_srli_epi32(v, 16));
}
/* The caller supplies complete components, not row padding. Separate source
 * and destination storage is required, as for the original texture decoder. */
static inline void rsx_decode_endian_row(uint8_t* dst, const uint8_t* src,
                                        size_t bytes, unsigned component)
{
    size_t i = 0;
    if (component == 2u) {
        for (; bytes - i >= 16u; i += 16u)
            _mm_storeu_si128((__m128i*)(dst + i),
                rsx_wide_swap16(_mm_loadu_si128((const __m128i*)(src + i))));
    } else {
        for (; bytes - i >= 16u; i += 16u)
            _mm_storeu_si128((__m128i*)(dst + i),
                rsx_wide_swap32(_mm_loadu_si128((const __m128i*)(src + i))));
    }
    for (; i < bytes; i += component)
        for (unsigned b = 0; b < component; ++b)
            dst[i+b] = src[i+component-1u-b];
}
/* DEPTH24_D8: exact scalar conversion (24-bit integer -> float -> divide).
 * Do not replace division with approximate reciprocal multiplication. */
static inline void rsx_decode_depth24_row(uint8_t* dst, const uint8_t* src, size_t count)
{
    const __m128 scale = _mm_set1_ps(16777215.0f);
    size_t i = 0;
    for (; count - i >= 4u; i += 4u) {
        __m128i v = rsx_wide_swap32(_mm_loadu_si128((const __m128i*)(src + 4*i)));
        __m128 f = _mm_div_ps(_mm_cvtepi32_ps(_mm_srli_epi32(v, 8)), scale);
        memcpy(dst + 4*i, &f, 16);
    }
    for (; i < count; ++i) {
        const uint8_t* p = src + 4*i;
        uint32_t depth = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        float f = (float)depth / 16777215.0f;
        memcpy(dst + 4*i, &f, 4);
    }
}
/* 4x2 Morton tile for byte-preserving and component-endian formats.
 * Eight source texels: t0 t1 b0 b1 t2 t3 b2 b3. The caller guarantees
 * complete tiles, separate buffers, and supported sizes/components. */
static inline void rsx_decode_component_tile4x2(uint8_t* top,uint8_t* bottom,
    const uint8_t* src,unsigned bpp,unsigned component)
{
    if (bpp==1u) {
        __m128i v=_mm_loadl_epi64((const __m128i*)src);
        v=_mm_shufflelo_epi16(v,_MM_SHUFFLE(3,1,2,0));
        uint32_t a=(uint32_t)_mm_cvtsi128_si32(v);
        uint32_t b=(uint32_t)_mm_cvtsi128_si32(_mm_srli_si128(v,4));
        memcpy(top,&a,4);memcpy(bottom,&b,4);
    } else if(bpp==2u) {
        __m128i v=_mm_loadu_si128((const __m128i*)src);
        if(component==2u)v=rsx_wide_swap16(v);
        v=_mm_shuffle_epi32(v,_MM_SHUFFLE(3,1,2,0));
        _mm_storel_epi64((__m128i*)top,v);
        _mm_storel_epi64((__m128i*)bottom,_mm_srli_si128(v,8));
    } else if(bpp==4u) {
        __m128i a=_mm_loadu_si128((const __m128i*)src);
        __m128i b=_mm_loadu_si128((const __m128i*)(src+16));
        if(component==2u){a=rsx_wide_swap16(a);b=rsx_wide_swap16(b);}
        else if(component==4u){a=rsx_wide_swap32(a);b=rsx_wide_swap32(b);}
        _mm_storeu_si128((__m128i*)top,_mm_unpacklo_epi64(a,b));
        _mm_storeu_si128((__m128i*)bottom,_mm_unpackhi_epi64(a,b));
    } else {
        const size_t half=2u*bpp;
        rsx_decode_endian_row(top,src,half,component);
        rsx_decode_endian_row(bottom,src+half,half,component);
        rsx_decode_endian_row(top+half,src+2u*half,half,component);
        rsx_decode_endian_row(bottom+half,src+3u*half,half,component);
    }
}
static inline void rsx_decode_depth24_tile4x2(uint8_t* top,uint8_t* bottom,
                                              const uint8_t* src)
{
    const __m128 scale=_mm_set1_ps(16777215.0f);
    __m128i a=rsx_wide_swap32(_mm_loadu_si128((const __m128i*)src));
    __m128i b=rsx_wide_swap32(_mm_loadu_si128((const __m128i*)(src+16)));
    a=_mm_castps_si128(_mm_div_ps(_mm_cvtepi32_ps(_mm_srli_epi32(a,8)),scale));
    b=_mm_castps_si128(_mm_div_ps(_mm_cvtepi32_ps(_mm_srli_epi32(b,8)),scale));
    _mm_storeu_si128((__m128i*)top,_mm_unpacklo_epi64(a,b));
    _mm_storeu_si128((__m128i*)bottom,_mm_unpackhi_epi64(a,b));
}

/* 4x2 Morton tile: two 2x2 tiles contiguous in source. The existing exact
 * packed16 conversion emits them in source order; interleave row halves. */
static inline void rsx_decode_packed16_tile4x2(uint8_t* top, uint8_t* bottom,
                                              const uint8_t* src, uint32_t fmt)
{
    uint8_t decoded[32];
    rsx_decode_packed16x8(decoded, src, fmt);
    __m128i a = _mm_loadu_si128((const __m128i*)decoded);
    __m128i b = _mm_loadu_si128((const __m128i*)(decoded + 16));
    _mm_storeu_si128((__m128i*)top, _mm_unpacklo_epi64(a, b));
    _mm_storeu_si128((__m128i*)bottom, _mm_unpackhi_epi64(a, b));
}
#endif
#endif
