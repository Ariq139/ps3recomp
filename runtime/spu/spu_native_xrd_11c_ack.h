#ifndef XRD_NATIVE_11C_ACK_H
#define XRD_NATIVE_11C_ACK_H
#include "spu_native_xrd_job_plan.h"

/* Replay-only image 103/152 mode: clear bit zero in the first IO
 * block's flag word and PUT it to the EA in the second IO block + 188.
 * Not the general graphics worker. Accept only the tested descriptor,
 * Context2 ABI and parameter shape; never infer other command modes. */
typedef struct xrd11c_ack_plan {
    uint32_t ea,tag,value;
} xrd11c_ack_plan;
static inline int xrd11c_ack_prepare(xrd11c_ack_plan *out,
    const spu_native_job_invocation *job,const uint8_t *ls,
    uint32_t ctx_ls,uint32_t flags,uint32_t abi_tag,uint32_t iface,
    uint32_t entry_slot,uint32_t entry)
{
    if(!out||!job||!ls||!job->image||!job->descriptor||job->descriptor_size!=256||
       job->fingerprint!=UINT64_C(0x11C79FF8C1948A26)||job->image_size!=55824||
       !xrd_span(job->job_ea,256)||flags!=1||abi_tag>31||iface!=0x3fb80||
       entry_slot!=0x3fb84||entry!=0x3ff10||ctx_ls>SPU_LS_SIZE-48||
       xrd6_be_word(ls+entry_slot)!=entry)return 0;
    const uint8_t *d=job->descriptor,*c=ls+ctx_ls;
    if(xrd6_be_word(d)||!xrd_span(xrd6_be_word(d+4)&~1u,job->image_size)||
       xrd_be16(d+8)*16u!=job->image_size||xrd_be16(d+10)!=16||
       xrd6_be_word(d+0x14)!=256||xrd_be16(d+0x1c)!=512||
       xrd6_be_word(d+0x30)!=192||!xrd_span(xrd6_be_word(d+0x34),192)||
       xrd6_be_word(d+0x38)!=64||!xrd_span(xrd6_be_word(d+0x3c),64))return 0;
    uint8_t allowed[256]={0};
    memset(allowed+4,1,8);memset(allowed+0x14,1,4);memset(allowed+0x1c,1,2);
    memset(allowed+0x30,1,16);
    if(!xrd_zero_except(d,256,allowed)||xrd6_be_word(c+0x14)!=0x2003fb80||
       xrd_be16(c+0x18)!=2||xrd_be16(c+0x1a)||xrd6_be_word(c+0x24)!=abi_tag||
       xrd6_be_word(c+0x28)||xrd6_be_word(c+0x2c)!=job->job_ea)return 0;
    const uint32_t io=xrd6_be_word(c);
    if(io!=((job->image_size+1023u)&~1023u)||io>SPU_LS_SIZE-1024||
       xrd6_be_word(c+0x1c)!=io+1024||xrd6_be_word(c+0x20)!=io+1024)return 0;
    for(unsigned i=0;i<4;++i)if(xrd6_be_word(c+4+4*i))return 0;
    const uint8_t *p=ls+io,*q=p+192;
    memset(allowed,0,sizeof allowed);memset(allowed+0x14,1,4);memset(allowed+0xbc,1,4);
    memset(allowed+192,1,4);
    if(!xrd_zero_except(p,256,allowed)||xrd6_be_word(p+0x14)!=1)return 0;
    uint32_t flag=xrd6_be_word(p+0xbc),ea=xrd6_be_word(q);
    if(!(flag&1u)||!xrd_span(ea,192))return 0;
    out->ea=ea+188;out->tag=abi_tag;out->value=flag&~1u;
    return 1;
}
/* Four bytes in guest byte order. Only a caller with the matching ordinary
 * PUT publication contract may execute; the current caller is offline. */
static inline int xrd11c_ack_execute(const xrd11c_ack_plan *p,xrd6_write_fn put,void *user)
{
    if(!p||!put)return -1;
    uint8_t bytes[4];xrd6_store_be_word(bytes,p->value);
    return put(user,p->ea,bytes,4);
}
#endif
