#ifndef PS3RECOMP_RSX_VERTEX_NORMALIZE_H
#define PS3RECOMP_RSX_VERTEX_NORMALIZE_H

/* Match the scalar decoder's division, including directed host rounding.
 * A split reciprocal multiply/add is only bit-exact under nearest rounding.
 * Do not build these parity-sensitive helpers with fast-math. */
#if defined(RSX_HAVE_SSE41)
#include <immintrin.h>
static inline __m128 rsx_div255(__m128 x)
{
    return _mm_div_ps(x, _mm_set1_ps(255.0f));
}
static inline __m128 rsx_div32767(__m128 x)
{
    return _mm_div_ps(x, _mm_set1_ps(32767.0f));
}
#elif defined(RSX_HAVE_NEON)
#include <arm_neon.h>
static inline float32x4_t rsx_div255_neon(float32x4_t x)
{
    return vdivq_f32(x, vdupq_n_f32(255.0f));
}
static inline float32x4_t rsx_div32767_neon(float32x4_t x)
{
    return vdivq_f32(x, vdupq_n_f32(32767.0f));
}
#endif
#endif
