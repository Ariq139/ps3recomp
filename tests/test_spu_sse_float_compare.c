/* Exact helper test: clang -std=c17 -O2 -msse2 -mno-avx -UNDEBUG
 * -fsanitize=address,undefined tests/test_spu_sse_float_compare.c -o test */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../runtime/spu/spu_sse_float_compare.h"

static int64_t ref_key(uint32_t x, int absval)
{
    if (!(x & 0x7f800000u)) return 0;
    int64_t m = x & 0x7fffffffu;
    return !absval && (x & 0x80000000u) ? -m : m;
}
static inline __m128i old_mag(__m128i x)
{
    __m128i m = _mm_and_si128(x, _mm_set1_epi32(0x7fffffff));
    __m128i denorm = _mm_cmpeq_epi32(_mm_and_si128(x, _mm_set1_epi32(0x7f800000)), _mm_setzero_si128());
    return _mm_andnot_si128(denorm, m);
}
static inline __m128i old_key(__m128i x)
{
    __m128i neg = _mm_srai_epi32(x, 31);
    return _mm_sub_epi32(_mm_xor_si128(old_mag(x), neg), neg);
}
#define OLD_FCEQ(a,b) _mm_cmpeq_epi32(old_key(a),old_key(b))
#define OLD_FCGT(a,b) _mm_cmpgt_epi32(old_key(a),old_key(b))
#define OLD_FCMEQ(a,b) _mm_cmpeq_epi32(old_mag(a),old_mag(b))
#define OLD_FCMGT(a,b) _mm_cmpgt_epi32(old_mag(a),old_mag(b))
static unsigned long long comparisons;
static void check(const uint32_t a[4],const uint32_t b[4])
{
    __m128i x=_mm_loadu_si128((const __m128i*)a),y=_mm_loadu_si128((const __m128i*)b);
    __m128i got[4]={spu_sse_fceq(x,y),spu_sse_fcgt(x,y),spu_sse_fcmeq(x,y),spu_sse_fcmgt(x,y)};
    __m128i old[4]={OLD_FCEQ(x,y),OLD_FCGT(x,y),OLD_FCMEQ(x,y),OLD_FCMGT(x,y)};
    for(unsigned k=0;k<4;k++){
        uint32_t g[4],o[4];_mm_storeu_si128((__m128i*)g,got[k]);_mm_storeu_si128((__m128i*)o,old[k]);
        for(unsigned i=0;i<4;i++){
            int64_t l=ref_key(a[i],k>=2),r=ref_key(b[i],k>=2);
            uint32_t want=(k&1?l>r:l==r)?UINT32_MAX:0;
            assert(g[i]==want&&o[i]==want);++comparisons;
        }
    }
}
static uint32_t rng=0xa713c9f5u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
int main(void)
{
    /* Exhaust sign/exponent combinations, including exponent-zero payloads
     * and exponent-255 values; exercise equal and neighboring fractions. */
    for(unsigned a=0;a<512;a++)for(unsigned b=0;b<512;b++){
        uint32_t x[4]={a<<23,(a<<23)|1,(a<<23)|0x7fffff,(a<<23)|0x345678};
        uint32_t y[4]={b<<23,(b<<23)|1,(b<<23)|0x7ffffe,(b<<23)|0x345678};
        check(x,y);
    }
    for(unsigned j=0;j<200000;j++){
        uint32_t a[4],b[4];
        for(unsigned i=0;i<4;i++){a[i]=next();b[i]=i==0?a[i]:i==1?a[i]^0x80000000u:i==2?a[i]+1u:next();}
        check(a,b);
    }
    printf("PASS: %llu lane comparisons against scalar and previous SIMD paths\n",comparisons);
    return 0;
}
