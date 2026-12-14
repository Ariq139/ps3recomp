#ifndef PS3RECOMP_SPU_NATIVE_XRD_LIVE_JOB_H
#define PS3RECOMP_SPU_NATIVE_XRD_LIVE_JOB_H
#include "spu_native_xrd_live_vertex.h"
#include "spu_native_xrd_live_clip.h"
#include "spu_native_xrd_live_packets.h"
#include "spu_native_xrd_live_layout.h"

/* Shared staged-job implementation. The owner supplies an independently
 * authenticated immutable image/descriptor, allocated work buffers and a
 * synchronous MFC transport. Range queries are side-effect-free. Successful
 * prepare authorizes geometry only, not lifetime/ownership of guest data. */
typedef int (*xrd_live_range_fn)(void *,uint32_t,uint32_t,int);
typedef int (*xrd_live_dma_fn)(void *,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint8_t *);
typedef struct xrd_live_span { uint32_t ea,n;int writing; } xrd_live_span;
typedef struct xrd_live_job {
    uint8_t params[144],projection[64];
    uint32_t weights[256*16];
    unsigned image,matrices,vertices,indices,stride,cache;
    xrd_live_layout layout;
    xrd_live_span spans[7];unsigned nspans;
} xrd_live_job;
static inline int xrd_live_overlap(uint32_t a,uint32_t n,uint32_t b,uint32_t m)
{ return (uint64_t)a+n>b&&(uint64_t)b+m>a; }
static inline int xrd_live_add_span(xrd_live_job *j,uint32_t ea,uint32_t n,int wr,
    xrd_live_range_fn range,void *u)
{
    if(j->nspans>=7||!n||ea<0x10000u||(ea&15u)||(uint64_t)ea+n>UINT64_C(0x100000000)||!range(u,ea,n,wr))return 0;
    for(unsigned i=0;i<j->nspans;++i){const xrd_live_span *s=&j->spans[i];
        if((wr||s->writing)&&xrd_live_overlap(ea,n,s->ea,s->n))return 0;
    }
    j->spans[j->nspans++]=(xrd_live_span){ea,n,wr};return 1;
}
static inline unsigned xrd_live_read_bytes(unsigned count,unsigned stride,unsigned chunk)
{ return count<chunk?(count*stride+15u)&~15u:(count/chunk+1)*chunk*stride; }
static inline int xrd_live_prepare(xrd_live_job *j,unsigned image,uint32_t base,
    const uint8_t p[144],const uint8_t projection[64],const uint32_t *weights,unsigned matrices,
    xrd_live_range_fn range,void *u)
{
    if(!j||!p||!projection||!weights||!range||!matrices||matrices>256)return 0;
    unsigned ss,ds,chunk,mode;
    switch(image){
    case 20482:ss=ds=20;chunk=408;mode=3;break;
    case 20483:ss=ds=24;chunk=340;mode=2;break;
    case 20484:ss=ds=28;chunk=280;mode=1;break;
    case 20489:ss=28;ds=20;chunk=280;mode=8;break;
    default:return 0;
    }
    const unsigned v=xrd_index_be32(p+0x5c),n=xrd_index_be32(p+0x60),flags=xrd_index_be32(p+0x68),ext=xrd_index_be32(p+0x78),pass2=xrd_index_be32(p+0x80);
    if(!v||v>8192||!n||n>32766||n%3||xrd_index_be32(p+0x64)!=(ss<<16|ds)||
       (flags!=(mode<<24)&&flags!=((mode<<24)|0x10000u))||
       (ext&~0x000c01ffu))return 0;
    if((ext&255u)>2||((ext>>16)!=0&&(ext>>16)!=4&&(ext>>16)!=8)||
       (ext&0xfe00u)||((ext&0x100u)!=0)!=(image==20489)||
       (pass2&&pass2!=0x01000000u)||((ext&255u)&&!xrd_index_be32(p+0x7c))||
       (pass2&&!xrd_index_be32(p+0x84))||xrd_index_be32(p+0x88)||xrd_index_be32(p+0x8c)||
       (image!=20489&&matrices!=1)||!xrd_clip_affine(weights,matrices))return 0;
    memset(j,0,sizeof(*j));j->image=image;j->matrices=matrices;j->vertices=v;j->indices=n;j->stride=ds;
    memcpy(j->params,p,144);memcpy(j->projection,projection,64);memcpy(j->weights,weights,matrices*64u);
    uint32_t vs=xrd_index_be32(p+0x40),vd=xrd_index_be32(p+0x44),is=xrd_index_be32(p+0x4c),id=xrd_index_be32(p+0x54);
    if(xrd_live_layout_init(&j->layout,image,base,vs,vd,is,n,!!(flags&0x10000u))||
       !xrd_live_add_span(j,vs,xrd_live_read_bytes(v,ss,chunk),0,range,u)||
       !xrd_live_add_span(j,is,xrd_live_read_bytes(n,2,4080),0,range,u)||
       !xrd_live_add_span(j,vd,v*ds,1,range,u)||!xrd_live_add_span(j,id,n*2u,1,range,u))return 0;
    /* Full input count bounds all possible filtered packet lengths. Validate
     * each enabled pass and its maximum rounded write before any DMA. */
    uint32_t words[512];xrd_packet b={words,512,0,0};
    for(unsigned pass=0;pass<3;++pass){
        if((pass==1&&!(ext&255u))||(pass==2&&!pass2))continue;
        uint32_t ea=xrd_index_be32(p+(pass==0?0x6c:pass==1?0x7c:0x84)),rel;
        if(xrd_packet_build(&b,image,p,pass,n))return 0;
        unsigned bytes=(b.used*4u+15u)&~15u;
        if(xrd_live_layout_packet(&j->layout,pass,bytes,&rel)||!xrd_live_add_span(j,ea,bytes,1,range,u))return 0;
    }
    return 1;
}
typedef struct xrd_live_run {
    const xrd_live_job *job; xrd_live_layout layout;
    uint8_t *ring,*vertex; xrd_clip_point *points;
    xrd_live_dma_fn dma; void *user;
    unsigned phase,vertex_used,kept,semantic,padding,packets,transfers;
} xrd_live_run;
static inline int xrd_live_transfer(xrd_live_run *r,uint32_t cmd,uint32_t ea,unsigned n,
    void *dst,const void *src,uint32_t rel)
{
    if(!n||rel>=XRD_LIVE_RING_BYTES||n>XRD_LIVE_RING_BYTES-rel)return -1;
    int wr=cmd==0x20u,allowed=0;
    for(unsigned i=0;i<r->job->nspans;++i){const xrd_live_span *s=&r->job->spans[i];
        if(wr==s->writing&&ea>=s->ea&&(uint64_t)ea+n<=(uint64_t)s->ea+s->n){allowed=1;break;}}
    if(!allowed)return -1;
    uint8_t *b=r->ring+rel;
    if(src)memmove(b,src,n);
    if(r->dma(r->user,cmd,r->layout.base+rel,ea,n,wr?0:3,b))return -1;
    if(dst)memcpy(dst,b,n);
    ++r->transfers;return 0;
}
static inline int xrd_live_get(void *u,uint32_t ea,void *dst,uint32_t n)
{
    xrd_live_run *r=u;uint32_t rel;
    int rc=r->phase==1?xrd_live_layout_vertex(&r->layout,0,ea,n,&rel):xrd_live_layout_index_get(&r->layout,ea,n,&rel);
    return rc?-1:xrd_live_transfer(r,0x40,ea,n,dst,NULL,rel);
}
static inline int xrd_live_put(void *u,uint32_t ea,const void *src,uint32_t n)
{
    xrd_live_run *r=u;uint32_t rel;
    if(r->phase==1&&((uint64_t)r->layout.vdst+r->vertex_used!=ea||n>r->job->vertices*r->job->stride-r->vertex_used))return -1;
    int rc=r->phase==1?xrd_live_layout_vertex(&r->layout,1,ea,n,&rel):xrd_live_layout_index_put(&r->layout,ea,n,&rel);
    if(rc||xrd_live_transfer(r,0x20,ea,n,NULL,src,rel))return -1;
    if(r->phase==1){memcpy(r->vertex+r->vertex_used,src,n);r->vertex_used+=n;}
    return 0;
}
static inline int xrd_live_chunk(void *u,unsigned done,uint32_t dst)
{ xrd_live_run *r=u;return xrd_live_layout_index_chunk(&r->layout,done,dst); }
static inline int xrd_live_packet(xrd_live_run *r,unsigned pass,unsigned count)
{
    const uint8_t *p=r->job->params;uint32_t words[512],rel;xrd_packet b={words,512,0,0};
    if(xrd_packet_build(&b,r->job->image,p,pass,count))return -1;
    unsigned semantic=4*b.used,n=(semantic+15u)&~15u;
    if(xrd_live_layout_packet(&r->layout,pass,n,&rel))return -1;
    for(unsigned i=0;i<b.used;++i)xrd6_store_be_word(r->ring+rel+4*i,words[i]);
    if(xrd_live_transfer(r,0x20,xrd_index_be32(p+(pass==0?0x6c:pass==1?0x7c:0x84)),n,NULL,r->ring+rel,rel))return -1;
    r->semantic+=semantic;r->padding+=n-semantic;++r->packets;return 0;
}
/* Caller owns ring (24576 bytes), vertex (vertices*stride) and points
 * (vertices elements). All allocation/eligibility checks precede this call.
 * Nonzero return is terminal once callbacks begin; never replay the lift. */
static inline int xrd_live_execute(xrd_live_run *r,const xrd_live_job *j,uint8_t *ring,
    uint8_t *vertex,xrd_clip_point *points,xrd_live_dma_fn dma,void *u)
{
    if(!r||!j||!ring||!vertex||!points||!dma||!j->nspans)return -1;
    memset(r,0,sizeof(*r));r->job=j;r->layout=j->layout;r->ring=ring;r->vertex=vertex;r->points=points;r->dma=dma;r->user=u;r->phase=1;
    xrd_live_vertex_plan v={j->image,j->layout.vsrc,j->layout.vdst,j->vertices,j->matrices,j->weights};
    if(xrd_live_vertex_phase(&v,xrd_live_get,xrd_live_put,r)||r->vertex_used!=j->vertices*j->stride)return -1;
    r->phase=2;
    if(xrd_clip_project(points,vertex,j->vertices,j->stride,j->projection)||
       xrd_index_phase_layout(points,j->vertices,j->layout.isrc,xrd_index_be32(j->params+0x54),j->indices,
          j->layout.cull,xrd_live_get,xrd_live_put,r,&r->kept,xrd_clip_keep,xrd_live_chunk))return -1;
    r->phase=3;
    return xrd_live_packet(r,0,r->kept)||((xrd_index_be32(j->params+0x78)&255u)&&xrd_live_packet(r,1,j->indices))||
       (xrd_index_be32(j->params+0x80)&&xrd_live_packet(r,2,j->indices))?-1:0;
}
#endif
