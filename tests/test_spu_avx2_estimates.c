/* Isolated previous-path and scalar-reference comparisons. The copied
 * LUTs below are the exact measured fractions in spu_helpers.h. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_avx2_estimates.h"
static const uint32_t frest[32] = {
    0x7FFBE0, 0x7F87A6, 0x70EF72, 0x708B40, 0x638B12, 0x633AEA, 0x5792C4, 0x574AA0,
    0x4CCA7E, 0x4C9262, 0x430A44, 0x42D62A, 0x3A2E12, 0x39FDFA, 0x3215E4, 0x31F1D2,
    0x2AA9BE, 0x2A85AC, 0x23D59A, 0x23BD8E, 0x1D8576, 0x1D8576, 0x17AD5A, 0x17AD5A,
    0x124543, 0x124543, 0x0D392D, 0x0D392D, 0x08851A, 0x08851A, 0x041D07, 0x041D07
};
static const uint32_t frsqest[64] = {
    0x350160, 0x34E954, 0x2F993D, 0x2F993D, 0x2AA523, 0x2AA523, 0x26190D, 0x26190D,
    0x21E4F9, 0x21E4F9, 0x1E00E9, 0x1E00E9, 0x1A5CD9, 0x1A5CD9, 0x16F8CB, 0x16F8CB,
    0x13CCC0, 0x13CCC0, 0x10CCB3, 0x10CCB3, 0x0E00AA, 0x0E00AA, 0x0B58A1, 0x0B58A1,
    0x08D498, 0x08D498, 0x067491, 0x067491, 0x043089, 0x043089, 0x020C83, 0x020C83,
    0x7FFDF4, 0x7FD1DE, 0x7859C8, 0x783DBA, 0x71559C, 0x71559C, 0x6AE57C, 0x6AE57C,
    0x64F561, 0x64F561, 0x5F7149, 0x5F7149, 0x5A4D33, 0x5A4D33, 0x55811F, 0x55811F,
    0x51050F, 0x51050F, 0x4CC8FE, 0x4CC8FE, 0x48D0F0, 0x48D0F0, 0x4510E4, 0x4510E4,
    0x4180D7, 0x4180D7, 0x3E24CC, 0x3E24CC, 0x3AF4C3, 0x3AF4C3, 0x37E8BA, 0x37E8BA
};
static inline __m128i old_lut(const uint32_t* tbl,int n,__m128i idx){
    const __m256i i8=_mm256_castsi128_si256(idx);
    const __m128i row=_mm_srli_epi32(idx,3);
    __m128i r=_mm256_castsi256_si128(_mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)tbl),i8));
    for(int k=1;k<n;k++){
        const __m128i v=_mm256_castsi256_si128(_mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)(tbl+8*k)),i8));
        r=_mm_blendv_epi8(r,v,_mm_cmpeq_epi32(row,_mm_set1_epi32(k)));
    }return r;
}
static inline __m128i old_frest(__m128i x,__m128i unused){(void)unused;
    const __m128i exp=_mm_and_si128(_mm_srli_epi32(x,23),_mm_set1_epi32(255));
    const __m128i idx=_mm_and_si128(_mm_srli_epi32(x,18),_mm_set1_epi32(31));
    const __m128i frac=_mm_and_si128(old_lut(frest,4,idx),_mm_set1_epi32(0x7fffff));
    __m128i rexp=_mm_sub_epi32(_mm_set1_epi32(253),exp);
    rexp=_mm_andnot_si128(_mm_cmpgt_epi32(exp,_mm_set1_epi32(252)),rexp);
    rexp=_mm_blendv_epi8(rexp,_mm_set1_epi32(255),_mm_cmpeq_epi32(exp,_mm_setzero_si128()));
    return _mm_or_si128(_mm_or_si128(_mm_and_si128(x,_mm_set1_epi32((int)0x80000000u)),_mm_slli_epi32(rexp,23)),frac);
}
static inline __m128i old_frsqest(__m128i x,__m128i unused){(void)unused;
    const __m128i exp=_mm_and_si128(_mm_srli_epi32(x,23),_mm_set1_epi32(255));
    const __m128i idx=_mm_and_si128(_mm_srli_epi32(x,18),_mm_set1_epi32(63));
    const __m128i frac=_mm_and_si128(old_lut(frsqest,8,idx),_mm_set1_epi32(0x7fffff));
    __m128i rexp=_mm_sub_epi32(_mm_set1_epi32(190),_mm_srli_epi32(_mm_add_epi32(exp,_mm_set1_epi32(1)),1));
    rexp=_mm_blendv_epi8(rexp,_mm_set1_epi32(255),_mm_cmpeq_epi32(exp,_mm_setzero_si128()));
    return _mm_or_si128(_mm_slli_epi32(rexp,23),frac);
}
static inline __m128i old_fi(__m128i a,__m128i est){
    const __m128i y=_mm_and_si128(a,_mm_set1_epi32(0x7ffff));
    const __m128i exp=_mm_and_si128(_mm_srli_epi32(est,23),_mm_set1_epi32(255));
    const __m128i base=_mm_slli_epi32(_mm_and_si128(_mm_srli_epi32(est,10),_mm_set1_epi32(0x1fff)),19);
    const __m128i sy=_mm_mullo_epi32(_mm_and_si128(est,_mm_set1_epi32(0x3ff)),y);
    const __m128i big=_mm_cmpeq_epi32(_mm_max_epu32(base,sy),base);
    const __m128i d=_mm_sub_epi32(base,sy);
    const __m128i frac=_mm_and_si128(_mm_blendv_epi8(_mm_srli_epi32(d,8),_mm_srli_epi32(d,9),big),_mm_set1_epi32(0x7fffff));
    const __m128i e2=_mm_sub_epi32(exp,_mm_andnot_si128(big,_mm_set1_epi32(1)));
    const __m128i r=_mm_or_si128(_mm_or_si128(_mm_and_si128(est,_mm_set1_epi32((int)0x80000000u)),_mm_slli_epi32(e2,23)),frac);
    const __m128i zero=_mm_or_si128(_mm_cmpeq_epi32(exp,_mm_setzero_si128()),_mm_cmpeq_epi32(e2,_mm_setzero_si128()));
    return _mm_andnot_si128(zero,r);
}
static inline __m128i new_frest(__m128i a,__m128i b){(void)b;return spu_avx2_frest(a,frest);}
static inline __m128i new_frsqest(__m128i a,__m128i b){(void)b;return spu_avx2_frsqest(a,frsqest);}
static uint32_t rng=0x39c6f61au;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static inline __m128i pack(const uint32_t a[4]){__m128i v;memcpy(&v,a,16);return v;}
static inline __m128i randomv(void){uint32_t a[4];for(unsigned i=0;i<4;i++)a[i]=next();return pack(a);}
static inline int equal(__m128i a,__m128i b){return _mm_movemask_epi8(_mm_cmpeq_epi8(a,b))==65535;}
#ifndef SPU_ESTIMATE_BENCH
static unsigned long long checks;
static uint32_t ref_frest(uint32_t x){unsigned e=(x>>23)&255u;return (x&0x80000000u)|((e==0?255u:e>=253?0u:253u-e)<<23)|frest[(x>>18)&31u];}
static uint32_t ref_frsqest(uint32_t x){unsigned e=(x>>23)&255u;return ((e==0?255u:190u-(e+1u)/2u)<<23)|frsqest[(x>>18)&63u];}
static uint32_t ref_fi(uint32_t x,uint32_t est){
    unsigned e=(est>>23)&255u;if(!e)return 0;
    uint64_t base=(UINT64_C(8192)+((est>>10)&8191u))<<19;
    uint64_t m=base-(uint64_t)(est&1023u)*(x&524287u);
    unsigned shift=m>=UINT64_C(0x100000000)?9u:8u;
    if(shift==8 && --e==0)return 0;
    return (est&0x80000000u)|(e<<23)|((uint32_t)(m>>shift)&0x7fffffu);
}
static void check(__m128i a,__m128i b){uint32_t x[4],y[4],r[4];memcpy(x,&a,16);memcpy(y,&b,16);
#define CHECK(n,expr) do{for(unsigned i=0;i<4;i++)r[i]=(expr);__m128i v=new_##n(a,b);assert(equal(v,old_##n(a,b)));assert(equal(v,pack(r)));checks+=8;}while(0)
    CHECK(frest,ref_frest(x[i]));CHECK(frsqest,ref_frsqest(x[i]));
    /* The actual FI arithmetic is unchanged. Compare both composed
     * estimate->FI pairs against the previous path and scalar reference. */
#define PAIR(n) do{for(unsigned i=0;i<4;i++)r[i]=ref_fi(y[i],ref_##n(x[i])); \
        __m128i v=old_fi(b,new_##n(a,b));assert(equal(v,old_fi(b,old_##n(a,b)))); \
        assert(equal(v,pack(r)));checks+=8;}while(0)
    PAIR(frest);PAIR(frsqest);
#undef PAIR
#undef CHECK
}
static __attribute__((noinline)) int run_tests(void){
    for(unsigned s=0;s<2;s++)for(unsigned e=0;e<256;e++)for(unsigned idx=0;idx<32;idx++){
        uint32_t a[4];for(unsigned j=0;j<4;j++)a[j]=(s<<31)|(e<<23)|(idx<<18)|(j==0?0:j==1?0x3ffffu:next()&0x3ffffu);
        check(pack(a),pack(a));check(pack(a),randomv());
    }
    const uint32_t exps[]={0,1,2,127,254,255},bases[]={0,1,2,1023,4095,8191},steps[]={0,1,2,511,1023},ys[]={0,1,2,262143,524286,524287};
    for(unsigned e=0;e<6;e++)for(unsigned b=0;b<6;b++)for(unsigned s=0;s<5;s++)for(unsigned y=0;y<6;y++){
        const uint32_t est=(exps[e]<<23)|(bases[b]<<10)|steps[s];
        check(_mm_setr_epi32(ys[y],ys[y]|(int)0xfff80000u,ys[y],ys[y]),_mm_setr_epi32(est,est,est|0x80000000u,est|0x80000000u));
    }
    for(unsigned i=0;i<250000;i++)check(randomv(),randomv());
    printf("PASS: %llu differential lane comparisons\n",checks);return 0;
}
__attribute__((target("sse2,no-sse3,no-ssse3,no-sse4.1,no-sse4.2,no-avx,no-avx2")))
int main(void){if(!__builtin_cpu_supports("avx2")){puts("SKIP: AVX2 unavailable");return 77;}return run_tests();}
#else
#include <time.h>
#define N 256u
#define ROUNDS 4000000u
static __m128i av[N],bv[N];static volatile uint32_t sink;
#define RUN(prefix,n) static __attribute__((noinline)) __m128i run_##prefix##_##n(void){ \
    __m128i a0=_mm_setzero_si128(),a1=a0,a2=a0,a3=a0; \
    for(unsigned i=0;i<ROUNDS;i+=4){unsigned k=i&(N-1); \
        a0=_mm_add_epi32(a0,prefix##_##n(av[k],bv[k]));a1=_mm_add_epi32(a1,prefix##_##n(av[k+1],bv[k+1])); \
        a2=_mm_add_epi32(a2,prefix##_##n(av[k+2],bv[k+2]));a3=_mm_add_epi32(a3,prefix##_##n(av[k+3],bv[k+3])); \
        __asm__ volatile("":::"memory");}return _mm_add_epi32(_mm_add_epi32(a0,a1),_mm_add_epi32(a2,a3));}
#define BOTH(n) RUN(old,n) RUN(new,n)
BOTH(frest) BOTH(frsqest)
/* Dependent estimate->interpolation loop, not a throughput-only test. */
#define CHAIN(prefix,n) static __attribute__((noinline)) __m128i run_##prefix##_chain_##n(void){ \
    __m128i x=av[0];for(unsigned i=0;i<ROUNDS;i++){unsigned k=i&(N-1); \
        x=old_fi(bv[k],prefix##_##n(x,bv[k])); \
        x=_mm_xor_si128(x,av[k]);}return x;}
CHAIN(old,frest) CHAIN(new,frest) CHAIN(old,frsqest) CHAIN(new,frsqest)
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(__m128i(*f)(void),__m128i ref){double t=now();__m128i r=f();double dt=now()-t;assert(equal(r,ref));sink=(uint32_t)_mm_cvtsi128_si32(r);return dt*1e9/ROUNDS;}
int main(void){for(unsigned i=0;i<N;i++){av[i]=randomv();bv[i]=randomv();}
#define TIME(n) do{__m128i ref=run_old_##n();for(unsigned i=0;i<7;i++){double v[2];for(unsigned j=0;j<2;j++){unsigned k=(i+j)&1;v[k]=bench(k?run_new_##n:run_old_##n,ref);}printf(#n " %u %.3f %.3f\n",i,v[0],v[1]);}}while(0)
TIME(frest);TIME(frsqest);TIME(chain_frest);TIME(chain_frsqest);return 0;}
#endif
