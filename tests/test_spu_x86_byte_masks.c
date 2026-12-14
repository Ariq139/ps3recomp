/* clang -std=c17 -O2 -msse4.1 -UNDEBUG -fsanitize=address,undefined tests/test_spu_x86_byte_masks.c -o test */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <smmintrin.h>
#include "../runtime/spu/spu_x86_byte_masks.h"
static uint32_t rng=0xd129f41bu;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static inline __m128i old_perm(__m128i v,__m128i ir)
{
    const __m128i oob=_mm_cmpeq_epi8(_mm_max_epu8(ir,_mm_set1_epi8(16)),ir);
    return _mm_shuffle_epi8(v,_mm_or_si128(_mm_xor_si128(ir,_mm_set1_epi8(3)),oob));
}
static inline __m128i old_apply(__m128i v,uint32_t count,unsigned op)
{
    const __m128i iota=_mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    if(op==0)return old_perm(v,_mm_and_si128(_mm_add_epi8(iota,_mm_set1_epi8((char)count)),_mm_set1_epi8(15)));
    __m128i sh=_mm_set1_epi8((char)(count&31u));
    return old_perm(v,op==1?_mm_add_epi8(iota,sh):_mm_sub_epi8(iota,sh));
}
static inline __m128i new_apply(__m128i v,uint32_t count,unsigned op)
{
    return op==0?spu_bm_rotate(v,count):op==1?spu_bm_shift_left(v,count):spu_bm_shift_right(v,count);
}
static void check(__m128i v,uint32_t count,unsigned op)
{
    uint8_t input[16],a[16],b[16];
    _mm_storeu_si128((__m128i*)input,v);
    _mm_storeu_si128((__m128i*)a,old_apply(v,count,op));
    _mm_storeu_si128((__m128i*)b,new_apply(v,count,op));
    for(int h=0;h<16;h++){
        int shift=(int)(count&(op?31u:15u));
        int src=(h^3)+(op==2?-shift:shift);
        if(!op)src&=15;
        uint8_t expect=src<0||src>=16?0:input[src^3];
        assert(a[h]==expect&&b[h]==expect);
    }
}
int main(void)
{
    unsigned vectors=0;
    for(unsigned trial=0;trial<10000;trial++){
        uint32_t input[4];for(unsigned i=0;i<4;i++)input[i]=next();
        __m128i v=_mm_loadu_si128((const __m128i*)input);
        for(unsigned low=0;low<32;low++){
            uint32_t c=(next()&~31u)|low;
            for(unsigned op=0;op<3;op++){check(v,c,op);++vectors;}
            /* Register BI forms and rotate-mask negative count semantics. */
            uint32_t b=(next()&~255u)|(low<<3);
            check(v,b>>3,0);check(v,b>>3,1);check(v,0u-c,2);check(v,0u-(b>>3),2);vectors+=4;
        }
    }
    printf("PASS: %u vector comparisons (%u bytes)\n",vectors,vectors*16u);
    return 0;
}
