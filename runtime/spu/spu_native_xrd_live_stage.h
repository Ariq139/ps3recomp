#ifndef PS3RECOMP_SPU_NATIVE_XRD_LIVE_STAGE_H
#define PS3RECOMP_SPU_NATIVE_XRD_LIVE_STAGE_H
#include "spu_native_xrd_live_job.h"

/* Decode only the captured Context2 descriptor shape. The caller checks
 * raw image identity, ABI, initial GPRs, private ownership and lifecycle.
 * This does not fetch guest memory or start DMA. */
static inline int xrd_live_stage_span(uint32_t ea,uint32_t n)
{ return ea>=0x10000u&&!(ea&15u)&&n&&(uint64_t)ea+n<=UINT64_C(0x100000000); }
static inline int xrd_live_prepare_staged(xrd_live_job *j,unsigned image,uint32_t image_size,
    uint32_t job_ea,const uint8_t d[256],const uint8_t ls[262144],xrd_live_range_fn range,void *u)
{
    const uint32_t cp=0x3fbc0u,dp=0x3fc00u;
    const int weighted=image==20489;
    if(!j||!d||!ls||!range||!xrd_live_stage_span(job_ea,256)||memcmp(d,ls+dp,256)||
       (image==20482?image_size!=25696:weighted?image_size!=29408:
        (image==20483||image==20484)?image_size!=26592:1))return 0;
    if(xrd_index_be32(d)||!xrd_live_stage_span(xrd_index_be32(d+4),image_size)||
       xrd_index_be16(d+8)*16u!=image_size||xrd_index_be16(d+10)!=8||
       xrd_index_be32(d+0x14)!=144||xrd_index_be32(d+0x18)!=24576||
       xrd_index_be16(d+0x1c)!=1536||xrd_index_be32(d+0x24)!=(weighted?16u:8u)||
       xrd_index_be32(d+0x30)!=144||xrd_index_be32(d+0x38)!=288||
       !xrd_live_stage_span(xrd_index_be32(d+0x34),144)||!xrd_live_stage_span(xrd_index_be32(d+0x3c),288))return 0;
    const uint32_t palbytes=weighted?xrd_index_be32(d+0x40):0;
    if(weighted&&(!palbytes||palbytes>16384||(palbytes&63u)||!xrd_live_stage_span(xrd_index_be32(d+0x44),palbytes)))return 0;
    for(unsigned i=0;i<256;++i)if(d[i]&&!(i>=4&&i<12)&&!(i>=0x14&&i<0x20)&&!(i>=0x24&&i<0x28)&&!(i>=0x30&&i<(weighted?0x48u:0x40u)))return 0;
    const uint32_t io=(image_size+1023u)&~1023u,base=io+1024,scratch=base+24576;
    const uint8_t *c=ls+cp,*p=ls+io;
    const uint32_t vertices=xrd_index_be32(p+0x5c),scr=xrd_index_be16(d+0x1e)*16u;
    if(!vertices||vertices>8192||scr!=vertices*16u+64u)return 0;
    const uint32_t cache=scratch+((24576u+scr+1023u)&~1023u),palette=cache+1024u;
    if(cache+288u>cp||(weighted&&palette+palbytes>cp)||
       xrd_index_be32(c)!=io||xrd_index_be32(c+4)!=cache||xrd_index_be32(c+8)!=(weighted?palette:0)||
       xrd_index_be32(c+12)||xrd_index_be32(c+16)||xrd_index_be32(c+0x14)!=0x2003fbf0u||
       xrd_index_be32(c+0x18)!=(weighted?0x00010002u:0x00010001u)||
       xrd_index_be32(c+0x1c)!=base||xrd_index_be32(c+0x20)!=scratch||xrd_index_be32(c+0x24)||
       xrd_index_be32(c+0x28)||xrd_index_be32(c+0x2c)!=job_ea||xrd_index_be32(c+0x30)||xrd_index_be32(c+0x34)!=0x3ff10u)return 0;
    uint32_t weights[256*16];unsigned matrices=weighted?palbytes/64:1;
    const uint8_t *w=weighted?ls+palette:p;
    for(unsigned i=0;i<matrices*16;++i)weights[i]=xrd_index_be32(w+4*i);
    if(!xrd_live_prepare(j,image,base,p,ls+cache,weights,matrices,range,u))return 0;
    j->cache=cache;
    const xrd_live_span protected_spans[]={
        {job_ea,256,0},{xrd_index_be32(d+4),image_size,0},{xrd_index_be32(d+0x34),144,0},
        {xrd_index_be32(d+0x3c),288,0},{xrd_index_be32(d+0x44),palbytes,0}};
    for(unsigned i=0;i<j->nspans;++i)if(j->spans[i].writing)
        for(unsigned k=0;k<sizeof protected_spans/sizeof protected_spans[0];++k)
            if(protected_spans[k].n&&xrd_live_overlap(j->spans[i].ea,j->spans[i].n,protected_spans[k].ea,protected_spans[k].n))return 0;
    return 1;
}
#endif
