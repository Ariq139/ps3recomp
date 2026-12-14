#ifndef XRD_NATIVE_B607_HIERARCHY_H
#define XRD_NATIVE_B607_HIERARCHY_H
#include "spu_native_xrd_b607_transform.h"

/* Offline arithmetic only. The caller supplies the actual parent matrix.
 * B607 at 0x354..0x3f4 forms two rounded products, then two FMAs,
 * then adds the partial sums. A sequential dot product is not equivalent
 * under SPU truncation. Do not reassociate or substitute host IEEE math.
 * Inputs and output are big-endian SPU bit patterns; exact aliasing is OK. */
static inline void xrd_b607_compose(uint8_t out[64],const uint8_t local[64],
                                    const uint8_t parent[64])
{
    u128 p[4],r[4];
    for(unsigned i=0;i<4;++i)for(unsigned k=0;k<4;++k)
        p[i]._u32[k]=xrd_b607_be32(parent+16*i+4*k);
    for(unsigned i=0;i<4;++i){
        u128 x=xrd_b607_splat(xrd_b607_be32(local+16*i));
        u128 y=xrd_b607_splat(xrd_b607_be32(local+16*i+4));
        u128 z=xrd_b607_splat(xrd_b607_be32(local+16*i+8));
        u128 w=xrd_b607_splat(xrd_b607_be32(local+16*i+12));
        u128 a=spu_fma(z,p[2],spu_fm(x,p[0]));
        u128 b=spu_fma(w,p[3],spu_fm(y,p[1]));
        r[i]=spu_fa(a,b);
    }
    for(unsigned i=0;i<4;++i)for(unsigned k=0;k<4;++k)
        xrd_b607_store32(out+16*i+4*k,r[i]._u32[k]);
}
#endif
