#ifndef PS3RECOMP_RSX_INDEX_PREPARE_H
#define PS3RECOMP_RSX_INDEX_PREPARE_H
#include <stdint.h>
#include <stddef.h>
#if defined(__x86_64__) || defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#define RSX_INDEX_SSE2 1
#else
#define RSX_INDEX_SSE2 0
#endif

/* Contiguous, non-flat triangle lists only. No reads beyond the input count.
 * The 20-bit base-index wrap is identical to the original scalar loop. */
static inline void rsx_index_decode_be(uint32_t* dst, const uint8_t* src,
    size_t count, unsigned width, uint32_t base, int simd)
{
    size_t i = 0;
#if RSX_INDEX_SSE2
    if (simd) {
        const __m128i zero = _mm_setzero_si128();
        const __m128i bias = _mm_set1_epi32((int)base);
        const __m128i mask = _mm_set1_epi32(0xFFFFF);
        if (width == 2) {
            for (; count - i >= 8; i += 8) {
                __m128i v = _mm_loadu_si128((const __m128i*)(src + 2*i));
                v = _mm_or_si128(_mm_slli_epi16(v, 8), _mm_srli_epi16(v, 8));
                __m128i a = _mm_and_si128(_mm_add_epi32(_mm_unpacklo_epi16(v, zero), bias), mask);
                __m128i b = _mm_and_si128(_mm_add_epi32(_mm_unpackhi_epi16(v, zero), bias), mask);
                _mm_storeu_si128((__m128i*)(dst + i), a);
                _mm_storeu_si128((__m128i*)(dst + i + 4), b);
            }
        } else {
            for (; count - i >= 4; i += 4) {
                __m128i v = _mm_loadu_si128((const __m128i*)(src + 4*i));
                v = _mm_or_si128(_mm_slli_epi16(v, 8), _mm_srli_epi16(v, 8));
                v = _mm_or_si128(_mm_slli_epi32(v, 16), _mm_srli_epi32(v, 16));
                _mm_storeu_si128((__m128i*)(dst + i), _mm_and_si128(_mm_add_epi32(v, bias), mask));
            }
        }
    }
#else
    (void)simd;
#endif
    for (; i < count; ++i) {
        const uint8_t* p = src + i * width;
        uint32_t v = width == 2 ? ((uint32_t)p[0] << 8) | p[1]
            : ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
        dst[i] = (v + base) & 0xFFFFFu;
    }
}

static inline void rsx_index_bounds(const uint32_t* ids, size_t count,
    uint32_t* lo, uint32_t* hi, int simd)
{
    uint32_t a = ids[0], b = a;
    size_t i = 1;
#if RSX_INDEX_SSE2
    if (simd && count >= 8) {
        const __m128i sign = _mm_set1_epi32((int)0x80000000u);
        __m128i mn = _mm_xor_si128(_mm_loadu_si128((const __m128i*)ids), sign), mx = mn;
        for (i = 4; count - i >= 4; i += 4) {
            __m128i v = _mm_xor_si128(_mm_loadu_si128((const __m128i*)(ids+i)), sign);
            __m128i c = _mm_cmpgt_epi32(mn, v);
            mn = _mm_or_si128(_mm_and_si128(c, v), _mm_andnot_si128(c, mn));
            c = _mm_cmpgt_epi32(v, mx);
            mx = _mm_or_si128(_mm_and_si128(c, v), _mm_andnot_si128(c, mx));
        }
        uint32_t lows[4], highs[4];
        _mm_storeu_si128((__m128i*)lows, _mm_xor_si128(mn, sign));
        _mm_storeu_si128((__m128i*)highs, _mm_xor_si128(mx, sign));
        for (unsigned j = 0; j < 4; ++j) {
            if (lows[j] < a) a = lows[j];
            if (highs[j] > b) b = highs[j];
        }
    }
#else
    (void)simd;
#endif
    for (; i < count; ++i) {
        if (ids[i] < a) a = ids[i];
        if (ids[i] > b) b = ids[i];
    }
    *lo = a; *hi = b;
}

static inline void rsx_index_rebase(uint32_t* ids, size_t count, uint32_t base, int simd)
{
    size_t i = 0;
#if RSX_INDEX_SSE2
    if (simd) {
        const __m128i bias = _mm_set1_epi32((int)base);
        for (; count - i >= 4; i += 4) {
            __m128i v = _mm_loadu_si128((const __m128i*)(ids+i));
            _mm_storeu_si128((__m128i*)(ids+i), _mm_sub_epi32(v, bias));
        }
    }
#else
    (void)simd;
#endif
    for (; i < count; ++i) ids[i] -= base;
}
#endif
