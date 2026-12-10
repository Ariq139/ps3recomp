/* clang -std=c17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG \
 * -fsanitize=address,undefined tests/test_spu_avx2_float_mul.c -o test */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../runtime/spu/spu_avx2_float_mul.h"

/* Independent scalar split/pack, matching the SPU exact lane contract. */
static uint32_t reference(uint32_t a,uint32_t b)
{
    unsigned ex=(a>>23)&255u,ey=(b>>23)&255u;
    if(!ex||!ey)return 0;
    uint64_t p=(uint64_t)((a&0x7fffffu)|0x800000u)*((b&0x7fffffu)|0x800000u);
    unsigned top=0;for(uint64_t q=p;q>>=1;)++top;
    int biased=(int)top+(int)ex+(int)ey-173;
    uint32_t sign=(a^b)&0x80000000u;
    if(biased<1)return 0;
    if(biased>255)return sign|0x7fffffffu;
    return sign|((uint32_t)biased<<23)|((uint32_t)(p>>(top-23))&0x7fffffu);
}
static inline __m128i narrow(__m256i m){return _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(m,_mm256_setr_epi32(0,2,4,6,0,2,4,6)));}
static inline __m128i plain0(__m128i x){
    __m128i e=_mm_srli_epi32(_mm_slli_epi32(x,1),24);
    return _mm_or_si128(_mm_and_si128(_mm_cmpgt_epi32(e,_mm_setzero_si128()),_mm_cmpgt_epi32(_mm_set1_epi32(255),e)),_mm_cmpeq_epi32(_mm_slli_epi32(x,1),_mm_setzero_si128()));
}
/* Copy of the previous double-width vector fast path. Rejected lanes
 * use the independent exact reference, not the new integer algorithm. */
static __attribute__((noinline,cold)) __m128i fix(__m128i r,__m128i ok,__m128i a,__m128i b)
{
    uint32_t x[4],y[4],z[4];_mm_storeu_si128((__m128i*)x,a);_mm_storeu_si128((__m128i*)y,b);_mm_storeu_si128((__m128i*)z,r);
    int m=_mm_movemask_ps(_mm_castsi128_ps(ok));
    for(unsigned i=0;i<4;i++)if(!(m&(1<<i)))z[i]=reference(x[i],y[i]);
    return _mm_loadu_si128((const __m128i*)z);
}
static inline __m128i previous(__m128i a,__m128i b)
{
    const __m256d d=_mm256_mul_pd(_mm256_cvtps_pd(_mm_castsi128_ps(a)),_mm256_cvtps_pd(_mm_castsi128_ps(b)));
    const __m256i u=_mm256_castpd_si256(d);
    const __m256i az=_mm256_cmpeq_epi64(_mm256_slli_epi64(u,1),_mm256_setzero_si256());
    const __m256i e=_mm256_sub_epi64(_mm256_and_si256(_mm256_srli_epi64(u,52),_mm256_set1_epi64x(0x7ff)),_mm256_set1_epi64x(1023));
    const __m256i good=_mm256_andnot_si256(_mm256_or_si256(_mm256_cmpgt_epi64(_mm256_set1_epi64x(-126),e),_mm256_cmpgt_epi64(e,_mm256_set1_epi64x(127))),_mm256_set1_epi64x(-1));
    const __m128i ok=_mm_and_si128(narrow(_mm256_or_si256(good,az)),_mm_and_si128(plain0(a),plain0(b)));
    const __m128i zm=narrow(az);
    const __m256d t=_mm256_castsi256_pd(_mm256_and_si256(u,_mm256_set1_epi64x(~0x1fffffffull)));
    const __m128i r=_mm_andnot_si128(_mm_and_si128(zm,_mm_set1_epi32((int)0x80000000u)),_mm_castps_si128(_mm256_cvtpd_ps(t)));
    return _mm_movemask_ps(_mm_castsi128_ps(ok))==15?r:fix(r,ok,a,b);
}
static uint32_t rng=0x20489ab1u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static unsigned long long checked;
static void check(const uint32_t a[4],const uint32_t b[4])
{
    __m128i x=_mm_loadu_si128((const __m128i*)a),y=_mm_loadu_si128((const __m128i*)b);
    uint32_t got[4],old[4];
    _mm_storeu_si128((__m128i*)got,spu_avx2_fm_exact(x,y));
    _mm_storeu_si128((__m128i*)old,previous(x,y));
    for(unsigned i=0;i<4;i++){
        uint32_t want=reference(a[i],b[i]);
        if(got[i]!=want||old[i]!=want)fprintf(stderr,"a=%08x b=%08x new=%08x old=%08x expected=%08x\n",a[i],b[i],got[i],old[i],want);
        assert(got[i]==want&&old[i]==want);++checked;
    }
}
int main(void)
{
    const unsigned saved=_mm_getcsr();
    const unsigned rounds[]={_MM_ROUND_NEAREST,_MM_ROUND_DOWN,_MM_ROUND_UP,_MM_ROUND_TOWARD_ZERO};
    for(unsigned mode=0;mode<4;mode++)for(unsigned fz=0;fz<2;fz++){
        _mm_setcsr((saved&~(_MM_ROUND_MASK|0x8040u))|rounds[mode]|(fz?0x8040u:0));
        for(unsigned a=0;a<512;a++)for(unsigned b=0;b<512;b++){
            uint32_t x[4]={a<<23,(a<<23)|1,(a<<23)|0x7fffff,(a<<23)|0x3504f3};
            uint32_t y[4]={b<<23,(b<<23)|0x7fffff,(b<<23)|0x7fffff,(b<<23)|0x3504f4};
            check(x,y);
        }
        for(unsigned n=0;n<200000;n++){
            uint32_t x[4],y[4];
            for(unsigned i=0;i<4;i++){x[i]=next();y[i]=next();}
            check(x,y);
        }
    }
    _mm_setcsr(saved);
    printf("PASS: %llu FM lane comparisons, all sign/exponent pairs, four rounding modes, FTZ/DAZ on/off\n",checked);
    return 0;
}
