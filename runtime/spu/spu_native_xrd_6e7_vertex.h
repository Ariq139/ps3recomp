#ifndef XRD_NATIVE_6E7_VERTEX_H
#define XRD_NATIVE_6E7_VERTEX_H
#include "spu_helpers.h"

/* Experimental workload arithmetic for images 6E7DE3E6FC4F280F and
 * 3459B0866D6A73E2, path 0x830.
 * Four independent vertices per SIMD vector, no GPRs, LS or dispatch.
 * Host-order 24/28-byte records: xyz (float bits), two signed 11/11/10
 * packed directions, and one/two preserved words. Matrix is row-major SPU float bits.
 * Source/destination must be identical or non-overlapping; count is a
 * multiple of four. Not a complete job handler or guest-memory API. */
static inline u128 xrd6_splat(uint32_t v)
{
    u128 r;
    for (unsigned i = 0; i < 4; ++i) r._u32[i] = v;
    return r;
}
static inline void xrd6_transform(const u128 m[16], const u128 v[3],
                                  u128 out[4], int position)
{
    for (unsigned k = 0; k < 4; ++k) {
        u128 t = spu_fm(m[4+k], v[1]);
        t = spu_fma(m[k], v[0], t);
        t = spu_fma(m[8+k], v[2], t);
        out[k] = spu_fa(t, position ? m[12+k] : spu_fm(m[12+k], xrd6_splat(0)));
    }
}
static inline u128 xrd6_decode(u128 packed, unsigned shift, unsigned width)
{
    u128 fixed;
    for (unsigned i = 0; i < 4; ++i)
        fixed._u32[i] = ((packed._u32[i] >> shift) & ((1u << width) - 1)) << (32-width);
    return spu_fma(spu_csflt(fixed, 124),
                   xrd6_splat(width == 11 ? 0x3f801002 : 0x3f802008),
                   xrd6_splat(width == 11 ? 0x3a001002 : 0x3a802008));
}
static inline u128 xrd6_encode(u128 v, unsigned width)
{
    return spu_cflts(spu_fma(xrd6_splat(width == 11 ? 0x3f7fe000 : 0x3f7fc000),
                              v, xrd6_splat(width == 11 ? 0xba000000 : 0xba800000)), 142);
}
static inline u128 xrd6_direction(const u128 m[16], u128 packed)
{
    u128 v[3] = {xrd6_decode(packed, 0, 11), xrd6_decode(packed, 11, 11),
                 xrd6_decode(packed, 22, 10)}, t[4];
    xrd6_transform(m, v, t, 0);
    u128 sum = spu_fm(t[1], t[1]);
    sum = spu_fma(t[0], t[0], sum);
    sum = spu_fma(t[2], t[2], sum);
    sum = spu_fma(t[3], t[3], sum);
    u128 e = spu_fi(sum, spu_frsqest(sum));
    /* The lift refines with 1 + one ULP, NOT 1.0. Changing this produces
     * a reproducible packed-word mismatch in the randomized replay. */
    u128 scale = spu_fma(spu_fnms(e, spu_fm(e, sum), xrd6_splat(0x3f800001)),
                         spu_fm(e, xrd6_splat(0x3f000000)), e);
    u128 x = xrd6_encode(spu_fm(t[0], scale), 11);
    u128 y = xrd6_encode(spu_fm(t[1], scale), 11);
    u128 z = xrd6_encode(spu_fm(t[2], scale), 10), result;
    for (unsigned i = 0; i < 4; ++i)
        result._u32[i] = (x._u32[i] >> 21) | ((y._u32[i] >> 21) << 11) |
                         ((z._u32[i] >> 22) << 22);
    return result;
}
static inline int xrd6_vertex(uint32_t *dst, const uint32_t *src,
                             const uint32_t matrix[16], unsigned count, unsigned words)
{
    if (!dst || !src || !matrix || (words != 6 && words != 7) ||
        count % 4 || count > UINT32_MAX/(words*4u)) return -1;
    u128 m[16];
    for (unsigned j = 0; j < 16; ++j) m[j] = xrd6_splat(matrix[j]);
    for (unsigned i = 0; i < count; i += 4) {
        u128 v[3], n, t, p[4];
        for (unsigned j = 0; j < 4; ++j) {
            const uint32_t *s = src + words*(i+j);
            for (unsigned k = 0; k < 3; ++k) v[k]._u32[j] = s[k];
            n._u32[j] = s[3]; t._u32[j] = s[4];
        }
        xrd6_transform(m, v, p, 1);
        n = xrd6_direction(m, n); t = xrd6_direction(m, t);
        for (unsigned j = 0; j < 4; ++j) {
            uint32_t *d = dst + words*(i+j);
            for (unsigned k = 0; k < 3; ++k) d[k] = p[k]._u32[j];
            d[3] = n._u32[j]; d[4] = t._u32[j];
            for (unsigned k = 5; k < words; ++k) d[k] = src[words*(i+j)+k];
        }
    }
    return 0;
}
static inline int xrd6_vertex24(uint32_t *dst, const uint32_t *src,
                                const uint32_t matrix[16], unsigned count)
{ return xrd6_vertex(dst,src,matrix,count,6); }
#endif
