/* Direct conversion differential; does not bypass the original lifter's
 * unmodelled-lane halt checks. AVX2 host required. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../runtime/spu/spu_avx2_float_to_int.h"
static uint32_t reference(uint32_t x,int i8,int u)
{
    unsigned be=(x>>23)&255u;
    uint32_t m=be?((x&0x7fffffu)|0x800000u):0;
    int sh=(int)be+23-(i8&255),neg=(x>>31)!=0;
    if(u){
        if(neg)return 0;
        if(sh>=9)return UINT32_MAX;
        return sh>=0?m<<sh:sh<=-24?0:m>>-sh;
    }
    if(sh>=8)return neg?0x80000000u:0x7fffffffu;
    uint32_t v=sh>=0?m<<sh:sh<=-24?0:m>>-sh;
    return neg?0u-v:v;
}
/* Previous production AVX2 arithmetic, independent of the new helper. */
static inline __m128i previous(__m128i x,int i8,int u)
{
    const __m128i be=_mm_and_si128(_mm_srli_epi32(x,23),_mm_set1_epi32(255));
    const __m128i isz=_mm_cmpeq_epi32(be,_mm_setzero_si128());
    const __m128i m=_mm_andnot_si128(isz,_mm_or_si128(_mm_and_si128(x,_mm_set1_epi32(0x7fffff)),_mm_set1_epi32(0x800000)));
    const __m128i sh=_mm_add_epi32(be,_mm_set1_epi32(23-(i8&255)));
    const __m128i lsh=_mm_max_epi32(sh,_mm_setzero_si128());
    const __m128i rsh=_mm_max_epi32(_mm_sub_epi32(_mm_setzero_si128(),sh),_mm_setzero_si128());
    __m128i v=_mm_blendv_epi8(_mm_srlv_epi32(m,rsh),_mm_sllv_epi32(m,lsh),_mm_cmpgt_epi32(sh,_mm_set1_epi32(-1)));
    const __m128i neg=_mm_srai_epi32(x,31);
    if(u){v=_mm_or_si128(v,_mm_cmpgt_epi32(sh,_mm_set1_epi32(8)));return _mm_andnot_si128(neg,v);}
    v=_mm_sub_epi32(_mm_xor_si128(v,neg),neg);
    return _mm_blendv_epi8(v,_mm_xor_si128(_mm_set1_epi32(0x7fffffff),neg),_mm_cmpgt_epi32(sh,_mm_set1_epi32(7)));
}
static uint32_t rng=0x6e7de3e6u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static unsigned long long comparisons;
static void check(const uint32_t a[4],int i8)
{
    const __m128i x=_mm_loadu_si128((const __m128i*)a);
    for(int u=0;u<2;u++){
        uint32_t got[4],old[4];
        _mm_storeu_si128((__m128i*)got,spu_avx2_cfl(x,i8,u));
        _mm_storeu_si128((__m128i*)old,previous(x,i8,u));
        for(unsigned j=0;j<4;j++){
            uint32_t want=reference(a[j],i8,u);
            if(got[j]!=want||old[j]!=want)fprintf(stderr,"x=%08x i8=%d unsigned=%d got=%08x old=%08x ref=%08x\n",a[j],i8,u,got[j],old[j],want);
            assert(got[j]==want&&old[j]==want);++comparisons;
        }
    }
}
int main(void)
{
    const unsigned saved=_mm_getcsr();
    const unsigned modes[]={_MM_ROUND_NEAREST,_MM_ROUND_DOWN,_MM_ROUND_UP,_MM_ROUND_TOWARD_ZERO};
    for(unsigned r=0;r<4;r++)for(unsigned fz=0;fz<2;fz++){
        _mm_setcsr((saved&~(_MM_ROUND_MASK|0x8040u))|modes[r]|(fz?0x8040u:0));
        for(int s=0;s<256;s++){
            for(unsigned e=0;e<512;e++){
                uint32_t a[4]={e<<23,(e<<23)|1,(e<<23)|0x7fffffu,(e<<23)|(next()&0x7fffffu)};
                check(a,s);
            }
            for(unsigned k=0;k<512;k++){
                uint32_t a[4];for(unsigned j=0;j<4;j++)a[j]=next();
                check(a,s);
            }
        }
    }
    _mm_setcsr(saved);
    printf("PASS: %llu lane comparisons; every scale/sign/exponent, selected fractions and random words; all MXCSR rounding modes and FTZ/DAZ\n",comparisons);
    return 0;
}
