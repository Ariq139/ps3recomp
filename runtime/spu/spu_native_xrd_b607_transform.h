#ifndef XRD_NATIVE_B607_TRANSFORM_H
#define XRD_NATIVE_B607_TRANSFORM_H
#include "spu_helpers.h"

/* Offline candidate for 20493/B60721C9C1AA64F2: the no-parent,
 * no-child, no-secondary-output transform-publication mode. No live VM
 * authorization. Every word is an SPU single bit pattern, not a host float. */
typedef int (*xrd_b607_read)(void*,uint32_t,void*,uint32_t);
typedef int (*xrd_b607_write)(void*,uint32_t,const void*,uint32_t);
static inline uint32_t xrd_b607_be32(const uint8_t *p)
{ return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static inline void xrd_b607_store32(uint8_t *p,uint32_t v)
{ p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v; }
static inline u128 xrd_b607_splat(uint32_t v)
{ u128 x;for(unsigned i=0;i<4;++i)x._u32[i]=v;return x; }
static inline u128 xrd_b607_rotate_xyz(u128 v,unsigned n)
{ u128 x=v;for(unsigned i=0;i<3;++i)x._u32[i]=v._u32[(i+n)%3];return x; }
static inline void xrd_b607_matrix(uint8_t dst[64],const uint8_t trs[48])
{
    u128 t,q,s;
    for(unsigned i=0;i<4;++i){t._u32[i]=xrd_b607_be32(trs+4*i);q._u32[i]=xrd_b607_be32(trs+16+4*i);s._u32[i]=xrd_b607_be32(trs+32+4*i);}
    const u128 one=xrd_b607_splat(0x3f800000),d=spu_fa(q,q),w=xrd_b607_splat(q._u32[3]);
    const u128 yzx=xrd_b607_rotate_xyz(q,1),zxy=xrd_b607_rotate_xyz(q,2);
    const u128 dyzx=xrd_b607_rotate_xyz(d,1),dzxy=xrd_b607_rotate_xyz(d,2);
    const u128 diag=spu_fnms(zxy,dzxy,spu_fnms(yzx,dyzx,one));
    const u128 minus=spu_fnms(dzxy,w,spu_fm(yzx,d));
    const u128 plus=spu_fma(zxy,d,spu_fm(dyzx,w));
    u128 rows[4];
    rows[0]._u32[0]=diag._u32[0];rows[0]._u32[1]=plus._u32[1];rows[0]._u32[2]=minus._u32[2];rows[0]._u32[3]=0;
    rows[1]._u32[0]=minus._u32[0];rows[1]._u32[1]=diag._u32[1];rows[1]._u32[2]=plus._u32[2];rows[1]._u32[3]=0;
    rows[2]._u32[0]=plus._u32[0];rows[2]._u32[1]=minus._u32[1];rows[2]._u32[2]=diag._u32[2];rows[2]._u32[3]=0;
    for(unsigned i=0;i<3;++i)rows[i]=spu_fm(rows[i],xrd_b607_splat(s._u32[i]));
    rows[3]=t;rows[3]._u32[3]=0x3f800000;
    for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)xrd_b607_store32(dst+16*i+4*j,rows[i]._u32[j]);
}
/* Strict shape: two already-staged 192/112-byte blocks, all unmodeled
 * fields zero. Input block 0 is an immutable snapshot of control_ea.
 * Context selector is zero, not the worker index. The caller must verify
 * the original image/descriptor/ABI and the entire memory contract. */
typedef struct xrd_b607_plan { uint32_t base,control_ea,flag; } xrd_b607_plan;
static inline int xrd_b607_prepare(xrd_b607_plan *out,const uint8_t *p,size_t psize,
                                  const uint8_t *q,size_t qsize,unsigned selector)
{
    if(!out||!p||!q||psize!=192||qsize!=112||selector!=0)return 0;
    for(unsigned i=0;i<192;++i)if(p[i]&&!(i>=0x14&&i<0x18)&&!(i>=0xbc&&i<0xc0))return 0;
    for(unsigned i=0;i<112;++i)if(q[i]&&!(i>=0x20&&i<0x28))return 0;
    const uint32_t flag=xrd_b607_be32(p+0xbc),control=xrd_b607_be32(q+0x20),base=xrd_b607_be32(q+0x24);
    if(xrd_b607_be32(p+0x14)!=1||(flag!=4&&flag!=20)||base<0x10000||control<0x10000||
       (base&15)||(control&15)||(uint64_t)base+208>UINT64_C(0x100000000)||
       (uint64_t)control+192>UINT64_C(0x100000000)||
       ((uint64_t)base+208>control&&(uint64_t)control+192>base))return 0;
    out->base=base;out->control_ea=control;out->flag=flag;return 1;
}
/* Verify the exact synthetic descriptor/Context2 geometry as well as the
 * staged parameters. The caller independently verifies raw image bytes.
 * This is intentionally a replay-only eligibility predicate. */
static inline uint32_t xrd_b607_be16(const uint8_t *p)
{ return (uint32_t)p[0]<<8|p[1]; }
static inline int xrd_b607_span(uint32_t ea,uint32_t bytes)
{ return ea>=0x10000u&&!(ea&15u)&&bytes&&(uint64_t)ea+bytes<=UINT64_C(0x100000000); }
static inline int xrd_b607_overlap(uint32_t a,uint32_t an,uint32_t b,uint32_t bn)
{ return (uint64_t)a+an>b&&(uint64_t)b+bn>a; }
static inline int xrd_b607_prepare_snapshot(xrd_b607_plan *out,
    uint64_t fingerprint,uint32_t image_size,uint32_t job_ea,
    const uint8_t ls[SPU_LS_SIZE],uint32_t desc_ls,uint32_t desc_size,
    uint32_t ctx_ls,uint32_t flags,uint32_t selector,uint32_t manager_iface,
    uint32_t manager_slot,uint32_t manager_entry)
{
    if(!out||!ls||fingerprint!=UINT64_C(0xB60721C9C1AA64F2)||image_size!=18320||
       !xrd_b607_span(job_ea,256)||desc_size!=256||desc_ls!=0x3fc00||ctx_ls!=0x3fbc0||
       flags!=3||selector||manager_iface||manager_slot||manager_entry!=0x3ff10)return 0;
    const uint8_t *d=ls+desc_ls,*c=ls+ctx_ls;
    const uint32_t io=(image_size+1023u)&~1023u,st=io+1024;
    if(xrd_b607_be32(d)||!xrd_b607_span(xrd_b607_be32(d+4)&~1u,image_size)||
       xrd_b607_be16(d+8)*16u!=image_size||xrd_b607_be16(d+10)!=16||
       xrd_b607_be32(d+0x14)!=512||xrd_b607_be16(d+0x1c)!=512||
       xrd_b607_be32(d+0x30)!=192||xrd_b607_be32(d+0x38)!=112)return 0;
    for(unsigned i=0;i<256;++i)
        if(d[i]&&!(i>=4&&i<12)&&!(i>=0x14&&i<0x18)&&!(i>=0x1c&&i<0x1e)&&!(i>=0x30&&i<0x40))return 0;
    if(xrd_b607_be32(c)!=io||xrd_b607_be32(c+0x14)!=0x2003fbf0||
       xrd_b607_be16(c+0x18)!=2||xrd_b607_be16(c+0x1a)||
       xrd_b607_be32(c+0x1c)!=st||xrd_b607_be32(c+0x20)!=st||
       xrd_b607_be32(c+0x24)||xrd_b607_be32(c+0x28)||xrd_b607_be32(c+0x2c)!=job_ea||
       xrd_b607_be32(c+0x34)!=manager_entry)return 0;
    for(unsigned i=0;i<4;++i)if(xrd_b607_be32(c+4+4*i))return 0;
    xrd_b607_plan p;
    if(!xrd_b607_prepare(&p,ls+io,192,ls+io+192,112,selector)||
       xrd_b607_be32(d+0x34)!=p.control_ea)return 0;
    const uint32_t second=xrd_b607_be32(d+0x3c),binary=xrd_b607_be32(d+4)&~1u;
    if(!xrd_b607_span(second,112)||xrd_b607_overlap(second,112,p.control_ea,192)||
       xrd_b607_overlap(second,112,p.base,208)||xrd_b607_overlap(job_ea,256,p.base,208)||
       xrd_b607_overlap(job_ea,256,p.control_ea,192)||xrd_b607_overlap(binary,image_size,p.base,208)||
       xrd_b607_overlap(binary,image_size,p.control_ea,192))return 0;
    *out=p;return 1;
}
/* The first two reads occur before publication. Nonzero metadata is an
 * unsupported dependent-transform mode. A caller may not replay this job
 * after any callback starts without proving all effects are reversible. */
static inline int xrd_b607_execute(const xrd_b607_plan *p,xrd_b607_read read,
                                  xrd_b607_write write,void *user)
{
    uint8_t metadata[16],trs[48],matrix[64],flag[4];
    if(!p||!read||!write)return -1;
    if(read(user,p->base+192,metadata,sizeof metadata))return -1;
    for(unsigned i=0;i<sizeof metadata;++i)if(metadata[i])return -1;
    if(read(user,p->base+144,trs,sizeof trs))return -1;
    xrd_b607_matrix(matrix,trs);
    if(write(user,p->base+80,matrix,sizeof matrix)||write(user,p->base+16,matrix,sizeof matrix))return -1;
    xrd_b607_store32(flag,p->flag&~20u);
    return write(user,p->control_ea+188,flag,sizeof flag);
}
#endif
