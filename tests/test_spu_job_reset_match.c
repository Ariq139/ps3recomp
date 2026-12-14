/* Compare the actual reset-cache matcher with its previous scalar rule.
 * The benchmark times cache lookup and plan copies, not LS clearing. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/spu/spu_job_plan_cache.h"

#if defined(SPU_JOB_RESET_SIMD_MATCH) && SPU_JOB_RESET_SIMD_MATCH && \
    defined(__SSE2__) && (defined(__GNUC__) || defined(__clang__))
#ifndef SPU_JOB_RESET_SIMD_ACTIVE
#error "reset SIMD matcher was not selected"
#endif
#elif defined(SPU_JOB_RESET_SIMD_ACTIVE)
#error "unexpected reset SIMD matcher selection"
#endif

#if defined(_MSC_VER)
#define TEST_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define TEST_NOINLINE __attribute__((noinline))
#else
#define TEST_NOINLINE
#endif

static uint32_t rng=0x8f7718c5u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void be32(uint8_t* p,uint32_t n){p[0]=(uint8_t)(n>>24);p[1]=(uint8_t)(n>>16);p[2]=(uint8_t)(n>>8);p[3]=(uint8_t)n;}
static void entry(uint8_t* d,unsigned i,uint32_t sz,uint32_t ea){be32(d+48+8*i,sz);be32(d+52+8*i,ea);}
/* Previous scalar matcher, including exact invalid-shape key. */
static inline int old_match(const spu_job_plan_key* k,const uint8_t* desc,uint32_t size,const uint32_t args[8])
{
    if(k->size!=size || memcmp(k->args,args,sizeof(k->args)))return 0;
    const uint32_t dma=args[5],nc=args[6];
    if(!spu_job_plan_list_valid(size,dma,nc))
        return spu_job_plan_match(k,desc,size,args);
    for(uint32_t i=0;i<dma+nc;++i) {
        const uint8_t* a=k->descriptor+48u+8u*i;
        const uint8_t* b=desc+48u+8u*i;
        const uint32_t mask=i<dma?0x7fffu:UINT32_MAX;
        const uint32_t as=spu_job_reset_be32(a)&mask,bs=spu_job_reset_be32(b)&mask;
        const uint32_t ae=spu_job_reset_be32(a+4),be=spu_job_reset_be32(b+4);
        if((!as || !ae) && (!bs || !be))continue;
        if(as!=bs || !ae || !be ||
           (((uint64_t)ae+as>0x100000000ull)!=((uint64_t)be+bs>0x100000000ull)))return 0;
    }
    return 1;
}
static inline int old_reset_cached(spu_job_plan_cache* cache,
    spu_job_reset_plan* plan, const uint8_t* desc, uint32_t size,
    uint32_t binary, uint32_t io, uint32_t out, uint32_t stack,
    uint32_t scratch, uint32_t dma, uint32_t ncache)
{
    if (!cache || !desc || (size != 128 && size != 256))
        return spu_job_reset_make(plan,desc,size,binary,io,out,stack,scratch,dma,ncache);
    const uint32_t args[8] = {binary,io,out,stack,scratch,dma,ncache,0};
    for (unsigned i=0; i<SPU_JOB_PLAN_SLOTS; ++i) {
        const spu_job_reset_cached_entry* e=&cache->reset[i];
        if (old_match(&e->key,desc,size,args)) {
            *plan=e->plan;
            return e->result;
        }
    }
    memset(plan,0,sizeof(*plan));
    const int ok=spu_job_reset_make(plan,desc,size,binary,io,out,stack,scratch,dma,ncache);
    spu_job_reset_cached_entry* e=&cache->reset[cache->reset_next++ % SPU_JOB_PLAN_SLOTS];
    spu_job_plan_key_set(&e->key,desc,size,args);
    e->plan=*plan; e->result=ok;
    return ok;
}
static TEST_NOINLINE int old_one(spu_job_plan_cache* c,spu_job_reset_plan* p,
    const uint8_t* d,uint32_t size,const uint32_t* a)
{
    return old_reset_cached(c,p,d,size,a[0],a[1],a[2],a[3],a[4],a[5],a[6]);
}
static TEST_NOINLINE int new_one(spu_job_plan_cache* c,spu_job_reset_plan* p,
    const uint8_t* d,uint32_t size,const uint32_t* a)
{
    return spu_job_reset_cached(c,p,d,size,a[0],a[1],a[2],a[3],a[4],a[5],a[6]);
}
#ifndef SPU_RESET_MATCH_BENCH
static unsigned long long comparisons,hits,misses,plans,scalar_rejections;
static void check(const uint8_t* a,const uint8_t* b,uint32_t size,const uint32_t args[8]){
    spu_job_plan_key k={0};spu_job_plan_key_set(&k,a,size,args);
    const int want=old_match(&k,b,size,args);
    assert(spu_job_plan_reset_match(&k,b,size,args)==want);++comparisons;
    if(want)++hits;else ++misses;
}
static void check_plan(spu_job_plan_cache* old,spu_job_plan_cache* new,
    const uint8_t* d,uint32_t size,const uint32_t a[8]){
    spu_job_reset_plan p={0},q={0},ref={0};
    const int x=old_one(old,&p,d,size,a),y=new_one(new,&q,d,size,a);
    const int z=spu_job_reset_make(&ref,d,size,a[0],a[1],a[2],a[3],a[4],a[5],a[6]);
    assert(x==y&&y==z&&!memcmp(&p,&q,sizeof p)&&!memcmp(&q,&ref,sizeof q));
    assert(old->reset_next==new->reset_next);++plans;
}
int main(void){
    const uint32_t lengths[]={0,1,2,0x7ffe,0x7fff,0x8000,0x8001,0xffff,0x10000,UINT32_MAX};
    const uint32_t eas[]={0,1,0x12345,0x0000ffff,0x80000000,0xfffeffff,0xffff0000,0xffff7fff,0xffff8000,0xffff8001,0xfffffffe,UINT32_MAX};
    uint8_t a[256]={0},b[256]={0};
    spu_job_plan_cache old={0},new={0};
    for(unsigned size=128;size<=256;size+=128){
        const unsigned slots=(size-48u)/8u;
        /* A one-byte offset with allocation ending exactly at the
         * descriptor end catches vector overreads under ASan. */
        uint8_t* storage=malloc(size+1u);assert(storage);uint8_t* d=storage+1;
        for(unsigned nd=0;nd<=slots;nd++)for(unsigned nc=0;nc<=4&&nd+nc<=slots;nc++){
            uint32_t args[8]={4096,131072,0,4096,0,nd,nc,0};
            for(unsigned i=0;i<nd+nc;i++)entry(a,i,4096,0x10000+i*8192);
            memcpy(d,a,size);check(a,d,size,args);
            for(unsigned i=0;i<nd+nc;i++){
                for(unsigned l=0;l<sizeof lengths/sizeof lengths[0];l++)for(unsigned e=0;e<sizeof eas/sizeof eas[0];e++){
                    memcpy(b,a,size);entry(b,i,lengths[l],eas[e]);memcpy(d,b,size);
                    check(a,d,size,args);check(b,d,size,args);
                    /* Two altered addresses, including exact-end/wrap
                     * transitions, skipped entries and masked high bits. */
                    entry(b,i,lengths[l]^0x8000u,eas[(e+1)%12]);check(b,d,size,args);
                }
            }
        }
        for(unsigned i=0;i<125000;i++){
            const unsigned nd=next()%(slots+1),nc=next()%5;
            uint32_t args[8]={4096,131072,0,4096,0,nd,nc,0};
            if(i%13==0)args[5]=UINT32_MAX;
            if(i%17==0)args[6]=5;
            for(unsigned j=0;j<size;j++)a[j]=(uint8_t)next();
            memcpy(d,a,size);
            for(unsigned j=0;j<slots;j++){
                uint32_t n=i%3?4096u+16u*(next()%4):lengths[next()%10];
                uint32_t ea=i%4?0x10000u+(next()&0xffff0u):eas[next()%12];
                entry(a,j,n,ea);
                entry(d,j,n,(i%4)?0x10000u+(next()&0xffff0u):ea);
            }
            if(i%7==0)memcpy(d,a,size);
            if(i%11==0)d[next()%size]^=1u;
            check(a,d,size,args);
            check_plan(&old,&new,a,size,args);check_plan(&old,&new,d,size,args);
            check_plan(&old,&new,d,size,args);
            spu_job_plan_key k={0};spu_job_plan_key_set(&k,a,size,args);
            args[next()%8]^=1u;assert(!spu_job_plan_reset_match(&k,d,size,args));++comparisons;++scalar_rejections;
        }
        free(storage);
    }
    printf("PASS: %llu matcher comparisons (%llu matching, %llu different, %llu scalar-key rejections), %llu cache/plan comparisons\n",comparisons,hits,misses,scalar_rejections,plans);
    return 0;
}
#else
#include <time.h>
#define N 1024u
#define ROUNDS 300000u
static uint8_t desc[N][256];static uint32_t args[N][8],sizes[N];
static volatile uint64_t sink;
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
#define RUN(n) static TEST_NOINLINE uint64_t run_##n(void){spu_job_plan_cache cache={0};spu_job_reset_plan p;uint64_t sum=0;for(unsigned i=0;i<ROUNDS;i++){unsigned k=i&(N-1);sum+=(uint64_t)n##_one(&cache,&p,desc[k],sizes[k],args[k])+p.saved+p.count;}return sum+cache.reset_next;}
RUN(old) RUN(new)
static double bench(uint64_t(*f)(void),uint64_t ref){double t=now();uint64_t s=f();double dt=now()-t;assert(s==ref);sink=s;return dt*1e9/ROUNDS;}
int main(void){
    for(unsigned count=2;count<=24;count=count==2?8:count==8?16:count==16?24:25)for(unsigned kind=0;kind<5;kind++){
        for(unsigned i=0;i<N;i++){
            unsigned g=kind<=1?0:kind==2?i%4:kind==3?next()%4:next()%16;
            sizes[i]=count>10?256:128;uint32_t a[8]={4096,131072,0,4096,0,count,0,0};memcpy(args[i],a,sizeof a);
            for(unsigned j=0;j<count;j++){
                uint32_t sz=4096u+16u*((j+g)%4),ea=kind==0?0x10000u+j*8192u:0x10000u+(next()&0xffff0u);
                if(kind>=2)sz+=g*128;
                entry(desc[i],j,sz,ea);
            }
        }
        uint64_t ref=run_old();assert(run_new()==ref);
        for(unsigned p=0;p<7;p++){double v[2];for(unsigned j=0;j<2;j++){unsigned k=(p+j)&1;v[k]=bench(k?run_new:run_old,ref);}printf("%u %u %u %.3f %.3f\n",count,kind,p,v[0],v[1]);}
    }
    return 0;
}
#endif
