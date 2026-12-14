#ifndef PS3RECOMP_SPU_NATIVE_XRD_LIVE_CLIP_H
#define PS3RECOMP_SPU_NATIVE_XRD_LIVE_CLIP_H
#include "spu_native_xrd_live_index.h"
#include "spu_helpers.h"

/* Offline SPU clipping arithmetic recovered from the staged image's
 * vertex projection and triangle loops. Only the captured affine vertex
 * geometry is supported; the fourth position component is exactly 1.0.
 * The weighted image initializes its translation-W vector to 1.0 rather
 * than summing quantized weights (20489: 0x880, 0xb94, 0xc04, 0x1058). */
typedef struct xrd_clip_point { uint32_t x,y;unsigned outside,near; } xrd_clip_point;
static inline u128 xrd_clip_splat(uint32_t x)
{ u128 r;for(unsigned j=0;j<4;++j)r._u32[j]=x;return r; }
static inline int64_t xrd_clip_key(uint32_t x)
{ return !(x&0x7f800000u)?0:(x&0x80000000u)?-(int64_t)(x&0x7fffffffu):x; }
static inline int xrd_clip_affine(const uint32_t *matrices,unsigned count)
{
    if(!matrices||!count||count>256u)return 0;
    for(unsigned i=0;i<count;++i){
        const uint32_t *m=matrices+16*i;
        if(m[3]||m[7]||m[11]||m[15]!=0x3f800000u)return 0;
    }
    return 1;
}
/* xyz are the model-generated big-endian vertex records. Check the affine
 * source matrices separately before executing any vertex-phase callbacks. */
static inline int xrd_clip_project(xrd_clip_point *out,const uint8_t *positions,
    unsigned vertices,unsigned stride,const uint8_t matrix[64])
{
    if(!out||!positions||!matrix||!vertices||vertices>65536u||
       (stride!=20&&stride!=24&&stride!=28))return -1;
    u128 m[4];for(unsigned j=0;j<4;++j)for(unsigned k=0;k<4;++k)m[j]._u32[k]=xrd_index_be32(matrix+16*j+4*k);
    for(unsigned i=0;i<vertices;++i){
        const uint8_t *v=positions+stride*i;
        u128 c=spu_fm(m[1],xrd_clip_splat(xrd_index_be32(v+4)));
        c=spu_fma(m[0],xrd_clip_splat(xrd_index_be32(v)),c);
        c=spu_fma(m[2],xrd_clip_splat(xrd_index_be32(v+8)),c);
        c=spu_fma(m[3],xrd_clip_splat(0x3f800000u),c);
        uint32_t w=c._u32[3];int64_t aw=xrd_clip_key(w&0x7fffffffu);
        unsigned outside=0;
        /* The original compares strictly inside each plane. Failure of
         * an interior comparison includes equality at that boundary. */
        for(unsigned j=0;j<3;++j){int64_t k=xrd_clip_key(c._u32[j]);outside|=(unsigned)(k<=-aw)<<(2*j);outside|=(unsigned)(k>=aw)<<(2*j+1);}
        u128 twice=spu_fm(c,xrd_clip_splat(0x40000000u));
        u128 neg=spu_fm(twice,xrd_clip_splat(0xbf800000u));
        unsigned near=xrd_clip_key(neg._u32[2])>xrd_clip_key(w);
        u128 ws=xrd_clip_splat(w),e=spu_fi(ws,spu_frest(ws));
        u128 error=spu_fnms(ws,e,xrd_clip_splat(0x3f800001u));
        u128 xy=spu_fm(c,e);xy=spu_fma(error,xy,xy);
        out[i]=(xrd_clip_point){xy._u32[0],xy._u32[1],outside,near};
    }
    return 0;
}
static inline int xrd_clip_keep(const void *points,unsigned ia,unsigned ib,unsigned ic)
{
    const xrd_clip_point *p=points;const xrd_clip_point a=p[ia],b=p[ib],c=p[ic];
    if(a.outside&b.outside&c.outside)return 0;
    if(a.near||b.near||c.near)return 1;
    /* Subtract the first corner, exactly as the four-triangle loop. The
     * first product rounds before the second product/subtract is fused.
     * 20489: 0x1844..0x18c4. Do not change the corner or reassociate;
     * even a coincident projected triangle can have a nonzero result. */
    u128 v,base;
    v._u32[0]=b.x;v._u32[1]=b.y;v._u32[2]=c.x;v._u32[3]=c.y;
    base._u32[0]=a.x^0x80000000u;base._u32[1]=a.y^0x80000000u;
    base._u32[2]=base._u32[0];base._u32[3]=base._u32[1];
    u128 d=spu_fa(v,base);
    u128 prod=spu_fm(xrd_clip_splat(d._u32[1]),xrd_clip_splat(d._u32[2]));
    prod._u32[0]^=0x80000000u;prod._u32[1]=prod._u32[2]=prod._u32[3]=prod._u32[0];
    u128 det=spu_fma(xrd_clip_splat(d._u32[0]),xrd_clip_splat(d._u32[3]),prod);
    return xrd_clip_key(det._u32[0])>0;
}
#endif
