/* Valid-snapshot copy-loop comparison, including the once-per-job guard.
 * No reset, MFC operation or lifted execution is timed. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include "../runtime/spu/spu_stage_copy_plan.h"
#define COUNT 1024u
#define ROUNDS 512u
static uint8_t descs[COUNT][256],guest[65536],ls[SPU_STAGE_LS];
static uint32_t eas[COUNT];static volatile uint32_t sink;
static uint32_t rng=0x5a93b3c1u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void put32(uint8_t* p,uint32_t v){p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
/* Copies of the original snapshot-or-live reads, with an in-buffer
 * mock guest fallback. The timed valid snapshots never use that fallback. */
static inline uint32_t read32(uint32_t job_ea,const uint8_t* snapshot,uint32_t size,uint32_t ea){
    if(snapshot&&ea>=job_ea&&ea-job_ea<=size&&size-(ea-job_ea)>=4u)
        return spu_stage_be32(snapshot+(ea-job_ea));
    return spu_stage_be32(guest+ea);
}
static inline uint64_t read64(uint32_t job_ea,const uint8_t* snapshot,uint32_t size,uint32_t ea){
    return ((uint64_t)read32(job_ea,snapshot,size,ea)<<32)|read32(job_ea,snapshot,size,ea+4u);
}
#define COPY(NAME,FAST) \
static inline uint32_t NAME(uint32_t ea,const uint8_t* d,uint32_t size,uint32_t nd,uint32_t nc){ \
    const uint8_t* list=(FAST)?spu_stage_snapshot_list(d,ea,size,nd,nc):NULL; \
    uint32_t p=32768,q=1024,out=0; \
    for(uint32_t i=0;i<nc;i++){ \
        uint64_t e=list?spu_stage_snapshot_entry(list+8u*(nd+i)):read64(ea,d,size,ea+48u+8u*(nd+i)); \
        uint32_t sz=(uint32_t)(e>>32),src=(uint32_t)e; \
        if(!sz||!src)continue; \
        if(p+sz>SPU_STAGE_LS)break; \
        out+=p;memcpy(ls+p,guest+src,sz);p+=(sz+1023u)&~1023u; \
    } \
    for(uint32_t i=0;i<nd;i++){ \
        uint64_t e=list?spu_stage_snapshot_entry(list+8u*i):read64(ea,d,size,ea+48u+8u*i); \
        uint32_t sz=(uint32_t)(e>>32)&0x7fffu,src=(uint32_t)e; \
        if(!sz||!src)continue; \
        if(q+sz>SPU_STAGE_LS)break; \
        memcpy(ls+q,guest+src,sz);q+=(sz+15u)&~15u; \
    } \
    return out+p+q; \
}
COPY(previous,0)
COPY(optimized,1)
#define RUN(NAME,FN) \
static __attribute__((noinline)) uint32_t NAME(unsigned nd,unsigned nc){ \
    uint32_t sum=0; \
    for(unsigned j=0;j<ROUNDS;j++){__asm__ volatile("":::"memory"); \
        for(unsigned i=0;i<COUNT;i++){sum+=FN(eas[i],descs[i],256,nd,nc);sum+=ls[1024];}} \
    return sum; \
}
RUN(run_old,previous)
RUN(run_new,optimized)
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(unsigned,unsigned),unsigned nd,unsigned nc,uint32_t expect){
    double t=now();uint32_t r=fn(nd,nc);double dt=now()-t;assert(r==expect);sink=r;return dt*1e9/(COUNT*(double)ROUNDS);
}
int main(void){
    for(unsigned i=0;i<sizeof guest;i++)guest[i]=(uint8_t)next();
    for(unsigned i=0;i<COUNT;i++){
        eas[i]=16+next()%60000;
        for(unsigned j=0;j<14;j++){put32(descs[i]+48+8*j,16+16*(j%4));put32(descs[i]+52+8*j,1024+32*i+256*j);}
    }
    const unsigned counts[]={1,4,12};
    for(unsigned k=0;k<3;k++){
        unsigned nd=counts[k],nc=k?2:0;uint32_t expect=run_old(nd,nc);assert(run_new(nd,nc)==expect);
        for(unsigned r=0;r<7;r++){
            double a,b;if(r&1){b=bench(run_new,nd,nc,expect);a=bench(run_old,nd,nc,expect);}else{a=bench(run_old,nd,nc,expect);b=bench(run_new,nd,nc,expect);}
            printf("dma=%u cache=%u pair=%u %.3f %.3f ns/job\n",nd,nc,r,a,b);
        }
    }
    return 0;
}
