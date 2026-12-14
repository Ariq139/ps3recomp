/* Compare complete planner output against the previous implementation.
 * Payload transfers and runtime hooks are deliberately not executed. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../runtime/spu/spu_dma_list_runs.h"

static inline unsigned old_plan(const uint8_t* ls, uint32_t ls_size,
        uint32_t elem, uint32_t remaining, uint32_t dest, spu_dma_list_run* run)
{
    run->count = run->bytes = 0;
    if (remaining < 2u || (elem & 7u) || (dest & 15u) ||
        elem >= ls_size || dest >= ls_size || remaining > (ls_size - elem) / 8u)
        return 0;
    const uint32_t list_end = elem + remaining * 8u;
    /* If even the first minimum-size copy would overlap the list, don't
     * inspect any subsequent entry. */
    if (dest < list_end && (uint64_t)dest + 16u > elem) return 0;
    run->lsa = dest;
    for (unsigned i = 0; i < remaining && i < SPU_DMA_LIST_RUN_MAX; ++i) {
        /* A previous accepted copy is disjoint from the whole remaining list. */
        const uint8_t* p = ls + elem + i * 8u;
        const uint32_t size = spu_dma_list_be32(p);
        const uint32_t ea = spu_dma_list_be32(p + 4u);
        if (size < 16u || size > 0x4000u || (size & 15u) ||
            (ea & 15u) || ea < 0x10000u || ea > 0x10000000u - size)
            break; /* includes stall, zero length and reserved bits */
        if (!i) run->ea = ea;
        if (ea != run->ea + run->bytes || size > 0x4000u - run->bytes ||
            ((ea + size - 1u) >> 16) != (run->ea >> 16)) break;
        const uint32_t total = run->bytes + size;
        if (total > ls_size - dest ||
            (dest < list_end && (uint64_t)dest + total > elem)) break;
        run->sizes[i] = (uint16_t)size;
        run->bytes = total;
        ++run->count;
    }
    return run->count >= 2u ? run->count : 0u;
}
static uint32_t rng=0xc4df94d1u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void be32(uint8_t* p,uint32_t x){p[0]=(uint8_t)(x>>24);p[1]=(uint8_t)(x>>16);p[2]=(uint8_t)(x>>8);p[3]=(uint8_t)x;}
static void entry(uint8_t* p,uint32_t size,uint32_t ea){be32(p,size);be32(p+4,ea);}
#define LS 0x40000u
#if defined(_MSC_VER)
#define NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define NOINLINE __attribute__((noinline))
#else
#define NOINLINE
#endif
static NOINLINE unsigned old_one(const uint8_t* ls,uint32_t ls_size,uint32_t el,uint32_t n,uint32_t dest,spu_dma_list_run* r){return old_plan(ls,ls_size,el,n,dest,r);}
static NOINLINE unsigned new_one(const uint8_t* ls,uint32_t ls_size,uint32_t el,uint32_t n,uint32_t dest,spu_dma_list_run* r){return spu_dma_plan_get_run(ls,ls_size,el,n,dest,r);}
#ifndef SPU_LIST_LIMITS_BENCH
static unsigned long long cases,accepted,partial;
static void check(const uint8_t* ls,uint32_t ls_size,uint32_t el,uint32_t n,uint32_t dest){
    spu_dma_list_run a,b;memset(&a,0xa5,sizeof a);memset(&b,0xa5,sizeof b);
    unsigned x=old_one(ls,ls_size,el,n,dest,&a),y=new_one(ls,ls_size,el,n,dest,&b);
    assert(x==y&&!memcmp(&a,&b,sizeof a));++cases;accepted+=x!=0;partial+=!x&&a.count==1;
}
int main(void){
    uint8_t* buf=malloc(LS+1u);assert(buf);uint8_t* ls=buf+1;memset(ls,0,LS);
    const uint32_t lens[]={0,1,15,16,17,32,128,256,0x3ff0,0x4000,0x4010,0x7fff,0x8000,0x80000010u,UINT32_MAX};
    const uint32_t eas[]={0,0xffff,0x10000,0x10001,0x1bff0,0x1c000,0x1fff0,0x20000,0xfffbff0,0xfffc000,0xffffff0,0x10000000,UINT32_MAX};
    const uint32_t dests[]={0,16,0xff0,0x1000,0x1010,0x1100,0x1200,LS-16,LS-32,LS-0x4000,LS,UINT32_MAX};
    for(unsigned n=0;n<=40;n++)for(unsigned s=0;s<sizeof lens/sizeof lens[0];s++)for(unsigned e=0;e<sizeof eas/sizeof eas[0];e++){
        uint32_t ea=eas[e],sz=lens[s];for(unsigned i=0;i<n;i++){entry(ls+0x1000+8u*i,sz,ea);ea+=sz;}
        for(unsigned d=0;d<sizeof dests/sizeof dests[0];d++)check(ls,LS,0x1000,n,dests[d]);
    }
    for(unsigned k=0;k<500000;k++){
        uint32_t n=next()%65u, el=(next()%(LS/8u))*8u, dest=next()&(LS-16u);
        if(k%3==0)el=LS-8u*(n?n:1u); /* allocation boundary */
        if(k%5==0)dest=el&~15u;
        if(k%7==0)dest=(el-(next()%65u)*16u)&~15u;
        if(k%11==0)el|=1u;
        uint32_t ea=(0x10000u+(next()%0x0ffe0000u))&~15u;
        if(k%4==0)ea=(0x10000u+(next()%0x0ffe0000u))&~0xffffu;
        uint32_t max=el<LS?(LS-el)/8u:0;
        for(unsigned i=0;i<n&&i<max;i++){
            uint32_t sz=(1u+next()%64u)*16u;
            if(k%6==0&&i==k%33u)sz=lens[next()%(sizeof lens/sizeof lens[0])];
            if(k%9==0&&i==k%31u)ea=eas[next()%(sizeof eas/sizeof eas[0])];
            entry(ls+el+8u*i,sz,ea);ea+=sz;
        }
        check(ls,LS,el,n,dest);
        if(k%13==0)check(ls,LS,el,UINT32_MAX,dest);
    }
    /* Guarded exact-size allocation with last legal entry at end. */
    for(unsigned n=2;n<=40;n++){
        uint32_t bytes=512u+8u*n;uint8_t* small=malloc(bytes+1u);assert(small);
        for(unsigned i=0;i<n;i++)entry(small+1+512u+8u*i,16u,0x10000u+i*16u);
        check(small+1,bytes,512,n,0);free(small);
    }
    free(buf);printf("PASS: %llu complete planner comparisons (%llu accepted, %llu single-entry prefixes)\n",cases,accepted,partial);return 0;
}
#else
#include <time.h>
#define N 512u
#define ROUNDS 1000000u
static uint8_t lists[N][0x5000];static uint32_t counts[N],dests[N];
static volatile uint64_t sink;
#define RUN(n) static NOINLINE uint64_t run_##n(void){uint64_t sum=0;spu_dma_list_run r;for(unsigned i=0;i<ROUNDS;i++){unsigned k=i&(N-1);unsigned m=n##_one(lists[k],sizeof lists[k],0,counts[k],dests[k],&r);sum+=m+r.bytes;}return sum;}
RUN(old) RUN(new)
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint64_t(*f)(void),uint64_t ref){double t=now();uint64_t s=f();double dt=now()-t;assert(s==ref);sink=s;return dt*1e9/ROUNDS;}
int main(void){
    const unsigned ns[]={2,4,8,16,32};
    for(unsigned k=0;k<6;k++)for(unsigned pattern=0;pattern<5;pattern++){
        for(unsigned i=0;i<N;i++){
            unsigned n=k==5?ns[next()%5]:ns[k];counts[i]=n;dests[i]=0x1000u;
            uint32_t ea=0x10000u+(next()&0x0ffe0000u);
            for(unsigned j=0;j<n;j++){
                uint32_t sz=(1u+next()%8u)*16u;
                if(pattern==1&&j==1)ea+=16;
                if(pattern==2&&j==n/2)ea+=16;
                if(pattern==3&&j==0)sz=0x80000010u;
                if(pattern==4&&j==(i%n))sz=0;
                entry(lists[i]+8u*j,sz,ea);ea+=sz;
            }
        }
        uint64_t ref=run_old();assert(run_new()==ref);
        for(unsigned p=0;p<7;p++){double v[2];for(unsigned j=0;j<2;j++){unsigned b=(p+j)&1u;v[b]=bench(b?run_new:run_old,ref);}printf("%u %u %u %.3f %.3f\n",k==5?0:ns[k],pattern,p,v[0],v[1]);}
    }
    return 0;
}
#endif
