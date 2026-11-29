#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../libs/video/rsx_index_prepare.h"
#include "../runtime/spu/spu_job_reset_plan.h"

static uint32_t rng = 123456789;
static uint32_t random_u32(void) { rng ^= rng<<13; rng ^= rng>>17; rng ^= rng<<5; return rng; }
static void test_indices(void)
{
    uint8_t src[4*513+3];
    uint32_t a[515], b[515];
    for (unsigned width=2; width<=4; width+=2) {
        for (size_t n=1; n<=513; ++n) {
            for (size_t i=0; i<n*width+3; ++i) src[i]=(uint8_t)random_u32();
            uint32_t base=random_u32();
            a[0]=b[0]=0x12345678; a[n+1]=b[n+1]=0x87654321;
            rsx_index_decode_be(a+1,src+3,n,width,base,0);
            rsx_index_decode_be(b+1,src+3,n,width,base,1);
            assert(!memcmp(a,b,(n+2)*sizeof(*a)));
            assert(b[0]==0x12345678 && b[n+1]==0x87654321);
            /* Check unsigned extrema independently of the 20-bit decode. */
            for (size_t i=1; i<=n; ++i) a[i]=b[i]=random_u32();
            uint32_t lo,hi,x,y;
            rsx_index_bounds(a+1,n,&lo,&hi,0);
            rsx_index_bounds(b+1,n,&x,&y,1);
            assert(x==lo && y==hi);
            rsx_index_rebase(a+1,n,lo,0); rsx_index_rebase(b+1,n,lo,1);
            assert(!memcmp(a,b,(n+2)*sizeof(*a)));
        }
    }
}
static uint8_t baseline[SPU_JOB_RESET_LS], fast[SPU_JOB_RESET_LS], guest[SPU_JOB_RESET_LS];
static void be32(uint8_t* p, uint32_t v) {p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static void test_reset(void)
{
    for (unsigned trial=0; trial<200; ++trial) {
        uint8_t d[256]={0};
        uint32_t binary=1024+random_u32()%16384, io=32768, out=4096, stack=8192, scratch=1024;
        uint32_t input=8192+random_u32()%7000, cached=16384+random_u32()%9000;
        be32(d+48,input);be32(d+52,64);
        be32(d+56,1);be32(d+60,32768);
        be32(d+64,cached);be32(d+68,65536);
        for (size_t i=0;i<sizeof(guest);++i) guest[i]=(uint8_t)(i*37+trial);
        spu_job_reset_plan plan;
        assert(spu_job_reset_make(&plan,d,256,binary,io,out,stack,scratch,2,1));
        memset(baseline,0,sizeof(baseline));memset(fast,0xAB,sizeof(fast));
        spu_job_reset_clear(fast,&plan);
        uint32_t io_start=(binary+1023u)&~1023u;
        uint32_t cache_start=io_start+io+out+stack+scratch;
        /* Match original staging order: binary, cache entries, input entries. */
        memcpy(baseline,guest,binary);memcpy(fast,guest,binary);
        memcpy(baseline+cache_start,guest+65536,cached);memcpy(fast+cache_start,guest+65536,cached);
        memcpy(baseline+io_start,guest+64,input);memcpy(fast+io_start,guest+64,input);
        uint32_t second=io_start+((input+15)&~15u);
        baseline[second]=fast[second]=guest[32768];
        assert(!memcmp(baseline,fast,sizeof(fast)));
        assert(!spu_job_reset_make(&plan,d,128,binary,io,out,stack,scratch,11,1));
        assert(!spu_job_reset_make(&plan,d,256,binary,1,out,stack,scratch,2,1));
        assert(!spu_job_reset_make(&plan,d,256,binary,UINT32_MAX,out,stack,scratch,2,1));
        assert(!spu_job_reset_make(&plan,d,256,binary,io,out,stack,scratch,0,0));
        be32(d+68,UINT32_MAX);
        assert(!spu_job_reset_make(&plan,d,256,binary,io,out,stack,scratch,2,1));
    }
}
int main(void) {test_indices();test_reset();puts("SIMD index and overwrite-plan parity passed");return 0;}
