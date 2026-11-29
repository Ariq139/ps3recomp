#ifndef PS3RECOMP_AUDIO_SIMD_PCM_H
#define PS3RECOMP_AUDIO_SIMD_PCM_H
/* Compile only on the existing opt-in SSE2 mixer build. */
#include <emmintrin.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

static inline __m128 audio_pcm_load4(const void* src)
{
    __m128i v;
    memcpy(&v, src, 16);
    v = _mm_or_si128(_mm_slli_epi16(v,8), _mm_srli_epi16(v,8));
    v = _mm_or_si128(_mm_slli_epi32(v,16), _mm_srli_epi32(v,16));
    return _mm_castsi128_ps(v);
}

static inline void audio_pcm_add4(float out[4], const void* src, const void* prior, float level)
{
    __m128 a = audio_pcm_load4(src);
    __m128 b = audio_pcm_load4(prior);
    _mm_storeu_ps(out, _mm_add_ps(b, _mm_mul_ps(a, _mm_set1_ps(level))));
}

static inline int audio_pcm_disjoint(uint32_t src, uint32_t dst, uint32_t bytes)
{
    uint64_t se=(uint64_t)src+bytes, de=(uint64_t)dst+bytes;
    return bytes && !(src & 3u) && !(dst & 3u) &&
        se <= 0x100000000ull && de <= 0x100000000ull &&
        (se <= dst || de <= src);
}

/* Two frames per vector: FL FR FL FR. Keep the scalar operation order:
 * ((center + lfe) + rear) + side, then front, then prior mix. */
static inline void audio_mix_surround_constant(float* dst, const float* src,
                                                uint32_t frames, float level)
{
    if (!isfinite(level) || level < 0.0f) level = 0.0f;
    if (level > 1.0f) level = 1.0f;
    const __m128 gain = _mm_set1_ps(level);
    for (uint32_t i=0; i<frames; i+=2) {
        unsigned pair = i+1u < frames;
        const float* p = src + i*8u;
        const float* q = pair ? p+8 : p;
        __m128 a = _mm_mul_ps(audio_pcm_load4(p),gain);
        __m128 b = _mm_mul_ps(audio_pcm_load4(q),gain);
        __m128 c = _mm_mul_ps(audio_pcm_load4(p+4),gain);
        __m128 d = _mm_mul_ps(audio_pcm_load4(q+4),gain);
        __m128 front = _mm_movelh_ps(a,b);
        __m128 center = _mm_mul_ps(_mm_shuffle_ps(a,b,_MM_SHUFFLE(2,2,2,2)),_mm_set1_ps(0.707f));
        __m128 lfe = _mm_mul_ps(_mm_shuffle_ps(a,b,_MM_SHUFFLE(3,3,3,3)),_mm_set1_ps(0.5f));
        __m128 rear = _mm_mul_ps(_mm_movelh_ps(c,d),_mm_set1_ps(0.5f));
        __m128 side = _mm_mul_ps(_mm_shuffle_ps(c,d,_MM_SHUFFLE(3,2,3,2)),_mm_set1_ps(0.3f));
        __m128 mix = _mm_add_ps(front,_mm_add_ps(_mm_add_ps(_mm_add_ps(center,lfe),rear),side));
        if (pair) {
            _mm_storeu_ps(dst+i*2u,_mm_add_ps(_mm_loadu_ps(dst+i*2u),mix));
        } else {
            float tail[4];
            _mm_storeu_ps(tail,mix);
            dst[i*2u] += tail[0];
            dst[i*2u+1u] += tail[1];
        }
    }
}
#endif
