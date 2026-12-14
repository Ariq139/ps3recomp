#ifndef XRD_NATIVE_A96_VERTEX_H
#define XRD_NATIVE_A96_VERTEX_H
#include "spu_native_xrd_6e7_vertex.h"

/* Replay candidate for 20489's 28-byte packed skinning path. Four vertices
 * across host SIMD lanes; the four 64-byte palette matrices are gathered
 * per vertex. Input/output words are host order, not a guest memory view.
 * xyz, packed 11/11/10 normal, preserved word, BE byte weights, BE indices.
 * The caller must supply a bounded palette, nonoverlapping or identical
 * source/destination, and a count divisible by four. */
static inline int xrdA_vertex28(uint32_t *dst,const uint32_t *src,
    const uint32_t *palette,unsigned matrices,unsigned count)
{
    if(!dst||!src||!palette||!matrices||matrices>256||count%4||count>UINT32_MAX/28u)return -1;
    /* Reject all invalid indices before modifying output. */
    for(unsigned i=0;i<count;++i)for(unsigned k=0;k<4;++k)
        if(((src[7*i+6]>>(24-8*k))&255u)>=matrices)return -1;
    for(unsigned i=0;i<count;i+=4){
        u128 w[4],m[16],v[3],packed,p[4];
        unsigned idx[4][4];
        for(unsigned j=0;j<4;++j){
            const uint32_t *s=src+7*(i+j);
            for(unsigned k=0;k<3;++k)v[k]._u32[j]=s[k];
            packed._u32[j]=s[3];
            for(unsigned k=0;k<4;++k){
                w[k]._u32[j]=((s[5]>>(24-8*k))&255u)<<24;
                idx[k][j]=(s[6]>>(24-8*k))&255u;
            }
        }
        for(unsigned k=0;k<4;++k)
            w[k]=spu_fma(spu_cuflt(w[k],131),xrd6_splat(0x3b808080),xrd6_splat(0));
        for(unsigned k=0;k<16;++k){
            u128 g[4];
            for(unsigned j=0;j<4;++j)for(unsigned z=0;z<4;++z)
                g[z]._u32[j]=palette[idx[z][j]*16+k];
            u128 t=spu_fm(g[2],w[2]);
            t=spu_fma(g[3],w[3],t);
            t=spu_fma(g[1],w[1],t);
            m[k]=spu_fma(g[0],w[0],t);
        }
        xrd6_transform(m,v,p,1);
        packed=xrd6_direction(m,packed);
        for(unsigned j=0;j<4;++j){
            const uint32_t *s=src+7*(i+j);uint32_t *d=dst+7*(i+j);
            for(unsigned k=0;k<3;++k)d[k]=p[k]._u32[j];
            d[3]=packed._u32[j];d[4]=s[4];d[5]=s[5];d[6]=s[6];
        }
    }
    return 0;
}
#endif
