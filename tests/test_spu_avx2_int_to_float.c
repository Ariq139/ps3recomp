/* Isolated exact SIMD helper test. Requires an AVX2-capable host.
 * clang -std=c17 -O2 -mavx2 -Wall -Wextra -Werror \
 *   -fsanitize=address,undefined tests/test_spu_avx2_int_to_float.c -o test
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../runtime/spu/spu_avx2_int_to_float.h"

/* Independent integer reference: same SPU pack rule as scalar cxflt. */
static uint32_t reference(uint32_t x, unsigned scale, int signed_input)
{
    uint32_t sign = signed_input ? x & UINT32_C(0x80000000) : 0;
    uint32_t mag = sign ? 0u - x : x;
    if (!mag) return 0;
    unsigned top = 0;
    for (uint32_t v = mag; v >>= 1;) ++top;
    int biased = (int)top + (int)scale - 28;
    if (biased < 1) return 0;
    if (biased > 255) return sign | UINT32_C(0x7fffffff);
    uint32_t sig = top >= 23 ? mag >> (top - 23) : mag << (23 - top);
    return sign | ((uint32_t)biased << 23) | (sig & UINT32_C(0x7fffff));
}

/* Previous AVX2 double-width implementation, kept here as an independent
 * regression oracle as well as for checking the exact rounding behavior. */
static __m128i narrow(__m256i v)
{
    return _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(v,
        _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6)));
}
static __m128i previous_pack(__m256d d, __m128i sign, __m128i nz, int i8)
{
    const __m256i u = _mm256_castpd_si256(d);
    const __m128i top = _mm_sub_epi32(narrow(_mm256_and_si256(_mm256_srli_epi64(u, 52), _mm256_set1_epi64x(0x7FF))), _mm_set1_epi32(1023));
    const __m128i frac = _mm_and_si128(narrow(_mm256_srli_epi64(u, 29)), _mm_set1_epi32(0x7FFFFF));
    const __m128i biased = _mm_add_epi32(top, _mm_set1_epi32((i8 & 0xFF) - 28));
    __m128i r = _mm_or_si128(sign, _mm_or_si128(_mm_slli_epi32(biased, 23), frac));
    r = _mm_blendv_epi8(r, _mm_or_si128(sign, _mm_set1_epi32(0x7FFFFFFF)), _mm_cmpgt_epi32(biased, _mm_set1_epi32(255)));
    const __m128i flush = _mm_cmpgt_epi32(_mm_set1_epi32(1), biased);
    return _mm_and_si128(_mm_andnot_si128(flush, r), nz);
}
static __m128i previous(__m128i v, int i8, int signed_input)
{
    const __m128i nz = _mm_xor_si128(_mm_cmpeq_epi32(v, _mm_setzero_si128()), _mm_set1_epi32(-1));
    if (signed_input) {
        const __m256d d = _mm256_andnot_pd(_mm256_set1_pd(-0.0), _mm256_cvtepi32_pd(v));
        return previous_pack(d, _mm_and_si128(v, _mm_set1_epi32((int)0x80000000u)), nz, i8);
    }
    const __m256d d = _mm256_add_pd(_mm256_cvtepi32_pd(_mm_xor_si128(v, _mm_set1_epi32((int)0x80000000u))), _mm256_set1_pd(2147483648.0));
    return previous_pack(d, _mm_setzero_si128(), nz, i8);
}
static unsigned long long compared;
static void check(const uint32_t x[4], unsigned scale)
{
    __m128i v = _mm_loadu_si128((const __m128i*)x);
    for (int s = 0; s < 2; ++s) {
        uint32_t got[4], old[4];
        _mm_storeu_si128((__m128i*)got, s ? spu_avx2_csflt(v, (int)scale) : spu_avx2_cuflt(v, (int)scale));
        _mm_storeu_si128((__m128i*)old, previous(v, (int)scale, s));
        for (unsigned i = 0; i < 4; ++i) {
            uint32_t expected = reference(x[i], scale, s);
            if (got[i] != expected || old[i] != expected)
                fprintf(stderr, "x=%08x i8=%u signed=%d got=%08x old=%08x expected=%08x\n", x[i], scale, s, got[i], old[i], expected);
            assert(got[i] == expected && old[i] == expected);
            ++compared;
        }
    }
}
static uint32_t rng = 0x4978baceu;
static uint32_t next(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng;
}
int main(void)
{
    const unsigned csr = _mm_getcsr();
    const unsigned rounding[] = {_MM_ROUND_NEAREST, _MM_ROUND_DOWN, _MM_ROUND_UP, _MM_ROUND_TOWARD_ZERO};
    for (unsigned r = 0; r < 4; ++r) {
        _mm_setcsr((csr & ~_MM_ROUND_MASK) | rounding[r]);
        for (unsigned scale = 0; scale < 256; ++scale) {
            const uint32_t extremes[4] = {0, 1, 0x80000000u, 0xffffffffu};
            check(extremes, scale);
            for (unsigned bit = 0; bit < 32; ++bit) {
                uint32_t p = UINT32_C(1) << bit;
                uint32_t x[4] = {p - 1, p, p + 1, 0u - p};
                check(x, scale);
                uint32_t y[4] = {0u - p - 1, 0u - p + 1, p | (p >> 1), ~(p >> 1)};
                check(y, scale);
            }
            for (unsigned i = 0; i < 512; ++i) {
                uint32_t x[4];
                for (unsigned j = 0; j < 4; ++j) x[j] = next() >> (next() & 31u);
                check(x, scale);
            }
        }
    }
    _mm_setcsr(csr);
    printf("PASS: %llu lane comparisons against scalar and prior AVX2 paths, all scales/rounding modes\n", compared);
    return 0;
}
