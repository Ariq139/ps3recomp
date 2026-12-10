/* Isolated AVX2 arithmetic/packing differential test. No fast math.
 * clang -std=c17 -O2 -mavx2 -ffp-contract=off -UNDEBUG \
 * -fsanitize=address,undefined tests/test_spu_avx2_float_pack.c -o test */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_avx2_float_pack.h"

/* Independent exact integer sum/pack reference, following the existing SPU
 * scalar rules. A far smaller opposite-sign term borrows below the
 * dominant term's last bit; that is sufficient for 24-bit truncation. */
static uint32_t pack(uint32_t sign,unsigned __int128 m,int e)
{
    if(!m)return 0;
    uint64_t hi=(uint64_t)(m>>64),lo=(uint64_t)m;
    int top=hi?127-__builtin_clzll(hi):63-__builtin_clzll(lo);
    int be=top+e+127;
    if(be<1)return 0;
    if(be>255)return sign|0x7fffffffu;
    uint32_t frac=top>=23?(uint32_t)(m>>(top-23)):(uint32_t)(m<<(23-top));
    return sign|((uint32_t)be<<23)|(frac&0x7fffffu);
}
static uint32_t sum(uint32_t s,uint64_t m,int e,uint32_t t,uint64_t n,int f)
{
    if(!m)return pack(t,n,f);
    if(!n)return pack(s,m,e);
    if(e<f)return sum(t,n,f,s,m,e);
    int d=e-f;
    if(d>79)return s==t?pack(s,m,e):pack(s,((unsigned __int128)m<<1)-1,e-1);
    unsigned __int128 a=(unsigned __int128)m<<d,b=n;
    if(s==t)return pack(s,a+b,f);
    return a>=b?pack(s,a-b,f):pack(t,b-a,f);
}
static uint64_t significand(uint32_t x){return (x&0x7f800000u)?((x&0x7fffffu)|0x800000u):0;}
static int exponent(uint32_t x){return (int)((x>>23)&255u)-150;}
static uint32_t reference(uint32_t a,uint32_t b,uint32_t c,unsigned op)
{
    uint32_t s=a&0x80000000u,t=b&0x80000000u,u=c&0x80000000u;
    uint64_t m=significand(a),n=significand(b),p=significand(c);
    int e=exponent(a),f=exponent(b),g=exponent(c);
    if(op<2)return sum(s,m,e,t^(op?0x80000000u:0),n,f);
    return sum(s^t^(op==4?0x80000000u:0),m*n,e+f,u^(op==3?0x80000000u:0),p,g);
}
static inline __m128i narrow(__m256i m){return _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(m,_mm256_setr_epi32(0,2,4,6,0,2,4,6)));}
static inline __m128i bexp(__m128i x){return _mm_srli_epi32(_mm_slli_epi32(x,1),24);}
static inline __m128i zero(__m128i x){return _mm_cmpeq_epi32(_mm_slli_epi32(x,1),_mm_setzero_si128());}
static inline __m128i plain0(__m128i x){__m128i e=bexp(x);return _mm_or_si128(_mm_and_si128(_mm_cmpgt_epi32(e,_mm_setzero_si128()),_mm_cmpgt_epi32(_mm_set1_epi32(255),e)),zero(x));}
static inline __m256d wide(__m128i x){return _mm256_cvtps_pd(_mm_castsi128_ps(x));}
static inline __m128i previous_pack(__m256d d,__m128i* ok)
{
    const __m256i u=_mm256_castpd_si256(d);
    const __m256i az=_mm256_cmpeq_epi64(_mm256_slli_epi64(u,1),_mm256_setzero_si256());
    const __m256i e=_mm256_sub_epi64(_mm256_and_si256(_mm256_srli_epi64(u,52),_mm256_set1_epi64x(0x7ff)),_mm256_set1_epi64x(1023));
    const __m256i good=_mm256_andnot_si256(_mm256_or_si256(_mm256_cmpgt_epi64(_mm256_set1_epi64x(-126),e),_mm256_cmpgt_epi64(e,_mm256_set1_epi64x(127))),_mm256_set1_epi64x(-1));
    *ok=narrow(_mm256_or_si256(good,az));
    const __m128i zm=narrow(az);
    const __m256d t=_mm256_castsi256_pd(_mm256_and_si256(u,_mm256_set1_epi64x(~0x1fffffffull)));
    return _mm_andnot_si128(_mm_and_si128(zm,_mm_set1_epi32((int)0x80000000u)),_mm_castps_si128(_mm256_cvtpd_ps(t)));
}
static __attribute__((noinline,cold)) __m128i fix(__m128i r,__m128i ok,__m128i a,__m128i b,__m128i c,unsigned op)
{
    uint32_t x[4],y[4],z[4],out[4];_mm_storeu_si128((__m128i*)x,a);_mm_storeu_si128((__m128i*)y,b);_mm_storeu_si128((__m128i*)z,c);_mm_storeu_si128((__m128i*)out,r);
    int m=_mm_movemask_ps(_mm_castsi128_ps(ok));for(unsigned i=0;i<4;i++)if(!(m&(1<<i)))out[i]=reference(x[i],y[i],z[i],op);
    return _mm_loadu_si128((const __m128i*)out);
}
/* Production operand guards, previous boundary fallback, and experimental
 * direct correction/packing. Test both paths against the scalar contract. */
static inline __m128i apply(__m128i a,__m128i b,__m128i c,unsigned op,int fast)
{
    __m128i x=a,y=b,z=c,ok,pre;
    __m256d s,p,zz;
    if(op<2){
        if(op)y=_mm_xor_si128(y,_mm_set1_epi32((int)0x80000000u));
        __m128i gap=_mm_cmpgt_epi32(_mm_set1_epi32(30),_mm_abs_epi32(_mm_sub_epi32(bexp(x),bexp(y))));
        pre=_mm_and_si128(_mm_and_si128(plain0(x),plain0(y)),_mm_or_si128(gap,_mm_or_si128(zero(x),zero(y))));
        s=_mm256_add_pd(wide(x),wide(y));
    }else{
        if(op==3)z=_mm_xor_si128(z,_mm_set1_epi32((int)0x80000000u));
        if(op==4)x=_mm_xor_si128(x,_mm_set1_epi32((int)0x80000000u));
        pre=_mm_and_si128(_mm_and_si128(plain0(x),plain0(y)),plain0(z));
        p=_mm256_mul_pd(wide(x),wide(y));zz=wide(z);s=_mm256_add_pd(p,zz);
    }
    __m128i r=fast&&op>=2?spu_avx2_pack_fma(p,zz,&ok):previous_pack(s,&ok);
    if(op>=2&&!fast){
        __m256i boundary=_mm256_cmpeq_epi64(_mm256_and_si256(_mm256_castpd_si256(s),_mm256_set1_epi64x(0x1fffffff)),_mm256_setzero_si256());
        if(_mm256_movemask_pd(_mm256_castsi256_pd(boundary))){
            __m256d bad=_mm256_or_pd(_mm256_cmp_pd(_mm256_sub_pd(s,p),zz,_CMP_NEQ_UQ),_mm256_cmp_pd(_mm256_sub_pd(s,zz),p,_CMP_NEQ_UQ));
            ok=_mm_andnot_si128(narrow(_mm256_and_si256(boundary,_mm256_castpd_si256(bad))),ok);
        }
    }
    ok=_mm_and_si128(ok,pre);
    return _mm_movemask_ps(_mm_castsi128_ps(ok))==15?r:fix(r,ok,a,b,c,op);
}
static uint32_t rng=0x20483089u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static unsigned long long checked,packed;
static void check_pack(const uint64_t bits[4])
{
    __m128i ok;uint32_t out[4],valid[4];
    __m128i r=spu_avx2_pack_float(_mm256_castsi256_pd(_mm256_loadu_si256((const __m256i*)bits)),&ok);
    _mm_storeu_si128((__m128i*)out,r);_mm_storeu_si128((__m128i*)valid,ok);
    for(unsigned i=0;i<4;i++){
        uint64_t u=bits[i];unsigned e=(u>>52)&2047u;
        assert(valid[i]==(e==2047?0:UINT32_MAX));
        if(e!=2047){uint32_t want=pack((uint32_t)(u>>32)&0x80000000u,(u&0xfffffffffffffull)|(e?1ull<<52:0),e?(int)e-1075:-1074);assert(out[i]==want);}
        ++packed;
    }
}
static void check(const uint32_t a[4],const uint32_t b[4],const uint32_t c[4])
{
    __m128i x=_mm_loadu_si128((const __m128i*)a),y=_mm_loadu_si128((const __m128i*)b),z=_mm_loadu_si128((const __m128i*)c);
    for(unsigned op=2;op<5;op++){
        uint32_t got[4],old[4];_mm_storeu_si128((__m128i*)got,apply(x,y,z,op,1));_mm_storeu_si128((__m128i*)old,apply(x,y,z,op,0));
        for(unsigned i=0;i<4;i++){uint32_t want=reference(a[i],b[i],c[i],op);if(got[i]!=want||old[i]!=want)fprintf(stderr,"op=%u a=%08x b=%08x c=%08x new=%08x old=%08x want=%08x\n",op,a[i],b[i],c[i],got[i],old[i],want);assert(got[i]==want&&old[i]==want);++checked;}
    }
}
int main(void)
{
    const unsigned saved=_mm_getcsr();const unsigned modes[]={_MM_ROUND_NEAREST,_MM_ROUND_DOWN,_MM_ROUND_UP,_MM_ROUND_TOWARD_ZERO};
    for(unsigned m=0;m<4;m++)for(unsigned fz=0;fz<2;fz++){
        _mm_setcsr((saved&~(_MM_ROUND_MASK|0x8040u))|modes[m]|(fz?0x8040u:0));
        for(unsigned e=0;e<4096;e++){
            uint64_t base=(uint64_t)e<<52;uint64_t bits[4]={base,base|1,base|0xfffffffffffffull,base|0x1fffffffull};check_pack(bits);
        }
        /* Directed cancellation and rounding boundaries, including products
         * below Smin, the extended binade, and overflow beyond Smax. */
        static const uint32_t edges[]={0,1,0x007fffff,0x00800000,0x00800001,
            0x00ffffff,0x20000000,0x3effffff,0x3f000000,0x3f7fffff,
            0x3f800000,0x3f800001,0x40000000,0x5f800000,0x60000000,
            0x7effffff,0x7f000000,0x7f7fffff,0x7f800000,0x7fffffffu};
        for(unsigned i=0;i<20;i++)for(unsigned j=0;j<20;j++)for(unsigned k=0;k<20;k++){
            uint32_t a[4]={edges[i],edges[i]^0x80000000u,edges[i],edges[i]^0x80000000u};
            uint32_t b[4]={edges[j],edges[j],edges[j]^0x80000000u,edges[j]^0x80000000u};
            uint32_t c[4]={edges[k],edges[k],edges[k]^0x80000000u,edges[k]^0x80000000u};
            check(a,b,c);
        }
        for(unsigned n=0;n<200000;n++){
            uint32_t a[4],b[4],c[4];uint64_t bits[4];
            for(unsigned i=0;i<4;i++){
                a[i]=next();b[i]=next();c[i]=next();bits[i]=((uint64_t)next()<<32)|next();
                switch(n%6){
                case 0: a[i]=0x3f800000u|(a[i]&0x807fffffu);b[i]=0x3f800000u;c[i]=(c[i]&0x80000000u)|0x00800000u;break;
                case 1: a[i]=0x3f800000u;c[i]=b[i]^0x80000000u;break;
                case 2: a[i]&=0x807fffffu;break;
                case 3: a[i]=(a[i]&0x807fffffu)|((112u+next()%32u)<<23);b[i]=(b[i]&0x807fffffu)|((112u+next()%32u)<<23);c[i]=(c[i]&0x807fffffu)|((112u+next()%32u)<<23);break;
                case 4: a[i]=(a[i]&0x807fffffu)|((1u+next()%8u)<<23);b[i]=(b[i]&0x807fffffu)|((112u+next()%32u)<<23);c[i]&=0x80000000u;break;
                default:break;
                }
            }
            check_pack(bits);check(a,b,c);
        }
    }
    _mm_setcsr(saved);printf("PASS: %llu binary64 pack lanes and %llu FMA/FMS/FNMS comparisons\n",packed,checked);return 0;
}
