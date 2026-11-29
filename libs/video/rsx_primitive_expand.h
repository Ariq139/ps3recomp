#ifndef PS3RECOMP_RSX_PRIMITIVE_EXPAND_H
#define PS3RECOMP_RSX_PRIMITIVE_EXPAND_H
/* Included after rsx_raw_vertex_source and rsx_index_prepare.h.
 * Four triangles form a 12-output repeating pattern for every supported
 * primitive, including strip parity and flat provoking-vertex rotation.
 * Fan anchors have zero increment; other lanes advance by a fixed step. */
static inline void rsx_expand_sources(uint32_t* dst, uint32_t count,
    uint32_t first, uint32_t primitive, int flat, int simd)
{
    uint32_t i = 0;
#if RSX_INDEX_SSE2
    if (simd && count >= 24) {
        __m128i value[3], step[3];
        for (unsigned j = 0; j < 3; ++j) {
            uint32_t a[4], b[4];
            for (unsigned k = 0; k < 4; ++k) {
                unsigned lane = j*4+k;
                uint32_t s = rsx_raw_vertex_source(primitive, lane, flat);
                a[k] = first + s;
                b[k] = rsx_raw_vertex_source(primitive, lane+12, flat) - s;
            }
            value[j] = _mm_loadu_si128((const __m128i*)a);
            step[j] = _mm_loadu_si128((const __m128i*)b);
        }
        for (; count - i >= 12; i += 12) {
            for (unsigned j = 0; j < 3; ++j) {
                _mm_storeu_si128((__m128i*)(dst+i+4*j), value[j]);
                value[j] = _mm_add_epi32(value[j], step[j]);
            }
        }
    }
#else
    (void)simd;
#endif
    for (; i < count; ++i) dst[i] = first + rsx_raw_vertex_source(primitive, i, flat);
}
#endif
