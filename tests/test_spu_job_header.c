/* Differential immutable-header test and isolated decode microbenchmark.
 * The baseline copies spurs_job.c's snapshot checks and field arithmetic.
 * No payload access, context reset, OS API or lifted job is timed. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_job_header.h"

static uint32_t rng=0x64207bcdu;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
#ifndef SPU_JOB_HEADER_BENCH
static unsigned fallback_reads;
static uint32_t guest(uint32_t ea){++fallback_reads;return ea^0x98b76a54u;}
#else
/* No side effects in the timed fallback: the production g32/g16 are
 * ordinary memory reads. Valid benchmark headers never take this arm. */
static uint8_t mock_guest[1024];
static uint32_t guest(uint32_t ea){return spu_stage_be32(mock_guest+(ea&0x3fcu));}
#endif
static uint32_t old32(uint32_t job_ea,const uint8_t* snapshot,uint32_t snapshot_size,uint32_t ea)
{
    if(snapshot && ea>=job_ea && ea-job_ea<=snapshot_size && snapshot_size-(ea-job_ea)>=4u){
        const uint8_t* p=snapshot+(ea-job_ea);
        return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|(uint32_t)p[3];
    }
    return guest(ea);
}
static uint16_t old16(uint32_t job_ea,const uint8_t* snapshot,uint32_t snapshot_size,uint32_t ea)
{
    if(snapshot && ea>=job_ea && ea-job_ea<=snapshot_size && snapshot_size-(ea-job_ea)>=2u){
        const uint8_t* p=snapshot+(ea-job_ea);
        return (uint16_t)(((uint32_t)p[0]<<8)|(uint32_t)p[1]);
    }
    return (uint16_t)guest(ea);
}
static uint64_t old64(uint32_t job_ea,const uint8_t* snapshot,uint32_t size,uint32_t ea)
{
    return ((uint64_t)old32(job_ea,snapshot,size,ea)<<32)|old32(job_ea,snapshot,size,ea+4u);
}
static inline spu_job_header_fields old_header(const uint8_t* d,uint32_t ea,uint32_t size)
{
    return (spu_job_header_fields){
        (uint32_t)(old64(ea,d,size,ea+0x00)&~1ull),
        (uint32_t)old16(ea,d,size,ea+0x08)<<4,
        (uint32_t)old16(ea,d,size,ea+0x0A)/8u,
        old32(ea,d,size,ea+0x10),old32(ea,d,size,ea+0x14),old32(ea,d,size,ea+0x18),
        (uint32_t)old16(ea,d,size,ea+0x1C)<<4,
        (uint32_t)old16(ea,d,size,ea+0x1E)<<4,
        old32(ea,d,size,ea+0x24)/8u
    };
}
static inline spu_job_header_fields new_header(const uint8_t* d,uint32_t ea,uint32_t size,int enabled)
{
    const uint8_t* h=enabled?spu_job_snapshot_header(d,ea,size):NULL;
    return h?spu_job_decode_header(h):old_header(d,ea,size);
}
#ifndef SPU_JOB_HEADER_BENCH
static void equal(spu_job_header_fields a,spu_job_header_fields b)
{
    assert(a.ea_bin==b.ea_bin && a.size_bin==b.size_bin && a.n_dma==b.n_dma &&
        a.use_io==b.use_io && a.size_io==b.size_io && a.size_out==b.size_out &&
        a.size_stk==b.size_stk && a.size_scr==b.size_scr && a.n_cache==b.n_cache);
}
int main(void)
{
    uint8_t storage[257];uint8_t* d=storage+1;
    unsigned valid=0,rejected=0;
    for(unsigned i=0;i<200000u;i++){
        const uint32_t sizes[]={0,1,8,39,40,47,48,64,127,128,255,256};
        uint32_t size=sizes[next()%12],ea=next();
        if(i%5==0)ea=UINT32_MAX-(next()%300u);
        if(i%13==0)ea=UINT32_MAX-size+1u;
        const uint8_t* desc=i%11==0?NULL:d;
        for(unsigned j=0;j<256;j++)d[j]=(uint8_t)next();
        if(i%17==0)memset(d,0,256);
        if(i%19==0)memset(d,0xff,256);
        int ok=desc&&(size==128u||size==256u)&&(uint64_t)ea+size<=UINT64_C(0x100000000);
        assert((spu_job_snapshot_header(desc,ea,size)!=NULL)==ok);
        fallback_reads=0;
        spu_job_header_fields ref=old_header(desc,ea,size);
        unsigned reads=fallback_reads;
        fallback_reads=0;equal(ref,new_header(desc,ea,size,1));assert(fallback_reads==reads);
        fallback_reads=0;equal(ref,new_header(desc,ea,size,0));assert(fallback_reads==reads);
        if(ok){assert(!reads);++valid;}else ++rejected;
    }
    assert(spu_job_snapshot_header(d,UINT32_MAX-127u,128)==d);
    assert(!spu_job_snapshot_header(d,UINT32_MAX-126u,128));
    assert(spu_job_snapshot_header(d,UINT32_MAX-255u,256)==d);
    assert(!spu_job_snapshot_header(d,UINT32_MAX-254u,256));
    printf("PASS: %u direct headers, %u fallback headers, both switch settings\n",valid,rejected);
    return 0;
}
#else
#include <time.h>
#define N 256u
#define ROUNDS 2000000u
static uint8_t descs[N][256];
static uint32_t eas[N],sizes[N];
static volatile uint64_t sink;
static inline uint64_t sum_fields(spu_job_header_fields h)
{
    return (uint64_t)h.ea_bin+h.size_bin+h.n_dma+h.use_io+h.size_io+h.size_out+h.size_stk+h.size_scr+h.n_cache;
}
#define RUN(NAME, EXPR) \
static __attribute__((noinline)) uint64_t NAME(void){ \
    uint64_t sum=0;for(unsigned i=0;i<ROUNDS;i++){unsigned k=i&(N-1u); \
    sum+=sum_fields(EXPR);}return sum;}
RUN(run_old,old_header(descs[k],eas[k],sizes[k]))
RUN(run_new,new_header(descs[k],eas[k],sizes[k],1))
static double now(void){struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);return ts.tv_sec+ts.tv_nsec*1e-9;}
static double bench(uint64_t (*fn)(void),uint64_t ref){double t=now();uint64_t s=fn();double dt=now()-t;assert(s==ref);sink=s;return dt*1e9/ROUNDS;}
int main(void){
    for(unsigned i=0;i<N;i++){eas[i]=next()&0x7fffff80u;sizes[i]=i&1?128u:256u;for(unsigned j=0;j<256;j++)descs[i][j]=(uint8_t)next();}
    for(unsigned i=0;i<sizeof(mock_guest);i++)mock_guest[i]=(uint8_t)next();
    const uint64_t ref=run_old();assert(run_new()==ref);
    for(unsigned i=0;i<7;i++){double v[2];for(unsigned j=0;j<2;j++){unsigned k=(i+j)&1;v[k]=bench(k?run_new:run_old,ref);}printf("pair=%u old=%.3f direct=%.3f ns/header\n",i,v[0],v[1]);}
    return 0;
}
#endif
