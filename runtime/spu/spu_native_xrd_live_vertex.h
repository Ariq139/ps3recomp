#ifndef PS3RECOMP_SPU_NATIVE_XRD_LIVE_VERTEX_H
#define PS3RECOMP_SPU_NATIVE_XRD_LIVE_VERTEX_H
#include "spu_native_xrd_a96_job28.h"

/* Capture-backed vertex PHASE, not a job replacement. These jobs continue
 * into index processing and publication after this function returns. Do not
 * register this in the staged runtime or fall back after starting DMA.
 * The caller supplies decoded, immutable matrix/palette data. */
typedef struct xrd_live_vertex_plan {
    uint32_t image, src, dst, count, matrices;
    const uint32_t *matrix_or_palette;
} xrd_live_vertex_plan;

static inline int xrd_live_vertex20(uint32_t *buf,const uint32_t matrix[16],unsigned count)
{
    u128 m[16];
    for(unsigned k=0;k<16;++k)m[k]=xrd6_splat(matrix[k]);
    for(unsigned i=0;i<count;i+=4){
        u128 v[3],n,p[4];
        for(unsigned j=0;j<4;++j){
            for(unsigned k=0;k<3;++k)v[k]._u32[j]=buf[5*(i+j)+k];
            n._u32[j]=buf[5*(i+j)+3];
        }
        xrd6_transform(m,v,p,1);
        n=xrd6_direction(m,n);
        for(unsigned j=0;j<4;++j){
            for(unsigned k=0;k<3;++k)buf[5*(i+j)+k]=p[k]._u32[j];
            buf[5*(i+j)+3]=n._u32[j];
        }
    }
    return 0;
}

static inline int xrd_live_vertex_phase(const xrd_live_vertex_plan *p,
    xrd6_read_fn read,xrd6_write_fn write,void *user)
{
    if(!p||!p->matrix_or_palette||!read||!write||!p->count||
       p->count>65536u||p->src<0x10000u||p->dst<0x10000u||
       ((p->src|p->dst)&15u))return -1;
    unsigned sw,dw,chunk;
    switch(p->image){
    case 20482: sw=dw=5;chunk=408;break;
    case 20483: sw=dw=6;chunk=340;break;
    case 20484: sw=dw=7;chunk=280;break;
    case 20489: sw=7;dw=5;chunk=280;break;
    default:return -1;
    }
    const int weighted=p->image==20489;
    if(weighted?(!p->matrices||p->matrices>256):p->matrices!=1)return -1;
    const uint32_t ss=4*sw,ds=4*dw;
    const uint64_t bytes=(uint64_t)p->count*ds;
    const uint64_t read_bytes=p->count<chunk?
        (((uint64_t)p->count*ss+15u)&~UINT64_C(15)):
        (uint64_t)(p->count/chunk+1)*chunk*ss;
    if((uint64_t)p->src+read_bytes>UINT64_C(0x100000000)||
       (uint64_t)p->dst+bytes>UINT64_C(0x100000000)||
       ((p->src!=p->dst||sw!=dw)&&(uint64_t)p->src+read_bytes>p->dst&&
        (uint64_t)p->dst+bytes>p->src))return -1;

    uint32_t buffers[2][2040];
    unsigned slot=0,done=0,current=p->count<chunk?p->count:chunk;
    if(read(user,p->src,buffers[0],(current*ss+15u)&~15u))return -1;
    while(done<p->count){
        unsigned next=p->count-done-current;
        if(next>chunk)next=chunk;
        if(current==chunk&&read(user,p->src+(done+current)*ss,buffers[slot^1],chunk*ss))return -1;
        uint32_t *b=buffers[slot];
        for(unsigned i=0;i<current*sw;++i)b[i]=xrd6_be_word((const uint8_t*)&b[i]);
        /* Every full chunk is divisible by four; zero-fill only the unused
         * lanes of a short tail. No padding lane is published. */
        const unsigned rounded=(current+3u)&~3u;
        for(unsigned i=current*sw;i<rounded*sw;++i)b[i]=0;
        int rc;
        if(weighted)rc=xrdA_vertex28(b,b,p->matrix_or_palette,p->matrices,rounded);
        else if(sw==5)rc=xrd_live_vertex20(b,p->matrix_or_palette,rounded);
        else rc=xrd6_vertex(b,b,p->matrix_or_palette,rounded,sw);
        if(rc)return -1;
        /* The captured 28->20 skinning mode drops weights and bone IDs.
         * Forward compaction cannot overwrite any unread input record. */
        if(sw!=dw)for(unsigned i=0;i<current;++i)
            memmove(b+i*dw,b+i*sw,ds);
        for(unsigned i=0;i<current*dw;++i)xrd6_store_be_word((uint8_t*)&b[i],b[i]);
        if(xrd6_publish_tail(write,user,p->dst+done*ds,b,current*ds))return -1;
        done+=current;current=next;slot^=1;
    }
    return 0;
}
#endif
