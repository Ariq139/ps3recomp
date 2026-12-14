/* Candidate comparisons against previous x86 helper implementations and
 * independent unsigned/scalar arithmetic. No lifted title execution. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_x86_integer_misc.h"
typedef union { uint8_t u8[16]; uint16_t u16[8]; int16_t s16[8]; uint32_t u32[4]; int32_t s32[4]; } vec;
static inline vec unpack(__m128i x){vec r;memcpy(&r,&x,16);return r;}
static inline __m128i pack(vec a){__m128i r;memcpy(&r,&a,16);return r;}
static inline __m128i old_mpyh(__m128i a,__m128i b,__m128i t){(void)t;return _mm_slli_epi32(_mm_mullo_epi32(_mm_srli_epi32(a,16),b),16);}
static inline __m128i old_mpyhh(__m128i a,__m128i b,__m128i t){(void)t;return _mm_mullo_epi32(_mm_srai_epi32(a,16),_mm_srai_epi32(b,16));}
static inline __m128i old_mpyhhu(__m128i a,__m128i b,__m128i t){(void)t;return _mm_mullo_epi32(_mm_srli_epi32(a,16),_mm_srli_epi32(b,16));}
static inline __m128i old_mpyhha(__m128i a,__m128i b,__m128i t){return _mm_add_epi32(old_mpyhh(a,b,t),t);}
static inline __m128i old_sumb(__m128i a,__m128i b,__m128i t){(void)t;vec x=unpack(a),y=unpack(b),r;for(int i=0;i<4;i++){uint32_t wa=x.u32[i],wb=y.u32[i];uint32_t sa=((wa>>24)&255)+((wa>>16)&255)+((wa>>8)&255)+(wa&255);uint32_t sb=((wb>>24)&255)+((wb>>16)&255)+((wb>>8)&255)+(wb&255);r.u32[i]=(sb<<16)|sa;}return pack(r);}
static inline __m128i old_xswd(__m128i a,__m128i b,__m128i t){(void)b;(void)t;vec x=unpack(a),r;for(int d=0;d<2;d++){int32_t v=x.s32[2*d+1];r.u32[2*d]=(uint32_t)(v>>31);r.u32[2*d+1]=(uint32_t)v;}return pack(r);}
static inline __m128i old_cgx(__m128i a,__m128i b,__m128i t){vec x=unpack(a),y=unpack(b),z=unpack(t),r;for(int i=0;i<4;i++)r.u32[i]=(uint32_t)(((uint64_t)(z.u32[i]&1u)+x.u32[i]+y.u32[i])>>32);return pack(r);}
static inline __m128i old_bgx(__m128i a,__m128i b,__m128i t){vec x=unpack(a),y=unpack(b),z=unpack(t),r;for(int i=0;i<4;i++)r.u32[i]=(uint32_t)(((uint64_t)y.u32[i]+(uint64_t)(~x.u32[i])+(z.u32[i]&1u))>>32);return pack(r);}
#define NEW2(n) static inline __m128i new_##n(__m128i a,__m128i b,__m128i t){(void)t;return spu_x86_##n(a,b);}
#define NEW1(n) static inline __m128i new_##n(__m128i a,__m128i b,__m128i t){(void)b;(void)t;return spu_x86_##n(a);}
NEW2(mpyh) NEW2(mpyhh) NEW2(mpyhhu) NEW2(sumb) NEW1(xswd)
#define new_cgx spu_x86_cgx
#define new_bgx spu_x86_bgx
#define new_mpyhha spu_x86_mpyhha
#define OPS(X) X(mpyh) X(mpyhh) X(mpyhhu) X(sumb) X(xswd) X(cgx) X(bgx) X(mpyhha)
static uint32_t rng=0xa96f7bfcu;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static inline __m128i randomv(void){vec r;for(unsigned i=0;i<4;i++)r.u32[i]=next();return pack(r);}
#ifndef SPU_MISC_BENCH
static unsigned long long checks;
static inline void equal(__m128i a,__m128i b){assert(_mm_movemask_epi8(_mm_cmpeq_epi8(a,b))==65535);++checks;}
static void check(__m128i a,__m128i b,__m128i t){
#define CHECK(n) equal(old_##n(a,b,t),new_##n(a,b,t));
    OPS(CHECK)
#undef CHECK
    vec x=unpack(a),y=unpack(b),z=unpack(t),rh,rhh,rhhu,rs,rx={0},rc,rb,rhha;
    for(unsigned i=0;i<4;i++){
        rh.u32[i]=((uint32_t)x.u16[2*i+1]*y.u16[2*i])<<16;
        rhh.u32[i]=(uint32_t)((int32_t)x.s16[2*i+1]*y.s16[2*i+1]);
        rhhu.u32[i]=(uint32_t)x.u16[2*i+1]*y.u16[2*i+1];
        rhha.u32[i]=rhh.u32[i]+z.u32[i];
        uint32_t sa=0,sb=0;for(unsigned j=0;j<4;j++){sa+=x.u8[4*i+j];sb+=y.u8[4*i+j];}rs.u32[i]=sa|(sb<<16);
        rc.u32[i]=(uint64_t)x.u32[i]+y.u32[i]+(z.u32[i]&1u)>UINT32_MAX;
        rb.u32[i]=y.u32[i]>x.u32[i]||(y.u32[i]==x.u32[i]&&(z.u32[i]&1u));
        rx.u32[i]=i&1?x.u32[i]:(x.u32[i+1]&0x80000000u?UINT32_MAX:0);
    }
#define REF(n,r) equal(new_##n(a,b,t),pack(r));
    REF(mpyh,rh) REF(mpyhh,rhh) REF(mpyhhu,rhhu) REF(sumb,rs) REF(xswd,rx) REF(cgx,rc) REF(bgx,rb) REF(mpyhha,rhha)
#undef REF
}
static __attribute__((noinline)) int run_tests(void){
    const uint32_t edge[]={0,1,2,0x7fff,0x8000,0xffff,0x10000,0x7fff0000,0x80000000,0xffff0000,0x7fffffff,0xfffffffe,0xffffffff};
    for(unsigned i=0;i<sizeof(edge)/sizeof(edge[0]);i++)for(unsigned j=0;j<sizeof(edge)/sizeof(edge[0]);j++)for(unsigned c=0;c<4;c++)
        check(_mm_set1_epi32((int)edge[i]),_mm_set1_epi32((int)edge[j]),_mm_set1_epi32((int)(c|0xa5a5a500u)));
    for(unsigned i=0;i<65536;i++){
        __m128i a=_mm_setr_epi32((int)(i|(i<<16)),(int)(i<<16),(int)i,(int)~i);
        check(a,randomv(),randomv());
    }
    for(unsigned i=0;i<200000;i++){
        __m128i a=randomv(),b=randomv(),t=randomv();
        if(i%4==0)b=a;else if(i%4==1)b=_mm_xor_si128(a,_mm_set1_epi32(-1));
        check(a,b,t);
    }
    printf("PASS: %llu full-vector comparisons\n",checks);return 0;
}
/* The CTest launcher is baseline x86-64 even when the fixture is built
 * with SSE4.1/AVX2; do not enter the ISA-specific body on an older CPU. */
__attribute__((target("sse2,no-sse3,no-ssse3,no-sse4.1,no-sse4.2,no-avx,no-avx2")))
int main(void){
#if defined(__AVX2__)
    if(!__builtin_cpu_supports("avx2")){puts("SKIP: AVX2 unavailable");return 77;}
#else
    if(!__builtin_cpu_supports("sse4.1")){puts("SKIP: SSE4.1 unavailable");return 77;}
#endif
    return run_tests();
}
#else
#include <time.h>
#define N 256u
#define ROUNDS 4000000u
static __m128i av[N],bv[N],tv[N];
static volatile uint32_t sink;
#define RUN(prefix,n) static __attribute__((noinline)) __m128i run_##prefix##_##n(void){ \
    __m128i acc0=_mm_setzero_si128(),acc1=acc0,acc2=acc0,acc3=acc0; \
    for(unsigned i=0;i<ROUNDS;i+=4){unsigned k=i&(N-1); \
        acc0=_mm_add_epi32(acc0,prefix##_##n(av[k],bv[k],tv[k])); \
        acc1=_mm_add_epi32(acc1,prefix##_##n(av[k+1],bv[k+1],tv[k+1])); \
        acc2=_mm_add_epi32(acc2,prefix##_##n(av[k+2],bv[k+2],tv[k+2])); \
        acc3=_mm_add_epi32(acc3,prefix##_##n(av[k+3],bv[k+3],tv[k+3])); \
        __asm__ volatile("":::"memory");} \
    return _mm_add_epi32(_mm_add_epi32(acc0,acc1),_mm_add_epi32(acc2,acc3));}
#define BOTH(n) RUN(old,n) RUN(new,n)
OPS(BOTH)
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(__m128i(*f)(void),__m128i ref){double t=now();__m128i r=f();double dt=now()-t;assert(_mm_movemask_epi8(_mm_cmpeq_epi8(r,ref))==65535);sink=(uint32_t)_mm_cvtsi128_si32(r);return dt*1e9/ROUNDS;}
int main(void){for(unsigned i=0;i<N;i++){av[i]=randomv();bv[i]=randomv();tv[i]=randomv();if(i%4==0)bv[i]=av[i];else if(i%4==1)bv[i]=_mm_xor_si128(av[i],_mm_set1_epi32(-1));}
#define TIME(n) do{__m128i ref=run_old_##n();for(unsigned i=0;i<7;i++){double v[2];for(unsigned j=0;j<2;j++){unsigned k=(i+j)&1;v[k]=bench(k?run_new_##n:run_old_##n,ref);}printf(#n " %u %.3f %.3f\n",i,v[0],v[1]);}}while(0);
OPS(TIME)
return 0;}
#endif
