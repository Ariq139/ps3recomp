/* Exact SPU single add/subtract. Copy the previous AVX2 ordinary fast path
 * and its scalar fallback; check the signed fixed-point implementation
 * and the hybrid path against an integer significand reference. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if defined(SPU_ADD_PRODUCTION_WRAPPER)
#include "../runtime/spu/spu_helpers.h"
#if !defined(PS3RECOMP_SPU_AVX2_FLOAT_ADD_H) || !defined(__AVX2__) || defined(SPU_SCALAR_HELPERS) || defined(__ARM_NEON) || !defined(SPU_AVX2_FLOAT_ADD) || !SPU_AVX2_FLOAT_ADD
#error "Wrapper fixture must select the AVX2 add/subtract experiment"
#endif
#else
#include "../runtime/spu/spu_avx2_float_add.h"
#endif

static inline uint32_t fa_test_pack(uint32_t sign,unsigned __int128 sig,int e2)
{
    uint64_t hi=(uint64_t)(sig>>64),lo=(uint64_t)sig;
    int top=hi?127-__builtin_clzll(hi):63-__builtin_clzll(lo);
    int e=top+e2+127;
    if(e>255)return sign|0x7fffffffu;
    if(e<1)return 0;
    uint32_t m=top>=23?(uint32_t)(sig>>(top-23)):(uint32_t)(sig<<(23-top));
    return sign|((uint32_t)e<<23)|(m&0x7fffffu);
}
/* Equivalent to the production scalar reference for two 24-bit terms. */
static inline uint32_t ref_lane(uint32_t x,uint32_t y)
{
    int ex=(x>>23)&255u,ey=(y>>23)&255u;
    if(!ex)return ey?y:0;
    if(!ey)return x;
    if(ex<ey){uint32_t t=x;x=y;y=t;int e=ex;ex=ey;ey=e;}
    uint32_t sx=x&0x80000000u,sy=y&0x80000000u;
    uint32_t mx=(x&0x7fffffu)|0x800000u,my=(y&0x7fffffu)|0x800000u;
    int d=ex-ey;
    if(d>79)return sx==sy?x:fa_test_pack(sx,2u*mx-1u,ex-151);
    unsigned __int128 a=(unsigned __int128)mx<<d,b=my;
    if(sx==sy)return fa_test_pack(sx,a+b,ey-150);
    if(a==b)return 0;
    return a>b?fa_test_pack(sx,a-b,ey-150):fa_test_pack(sy,b-a,ey-150);
}
static inline __m128i fa_test_narrow(__m256i m){return _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(m,_mm256_setr_epi32(0,2,4,6,0,2,4,6)));}
static inline __m128i fa_test_bexp(__m128i x){return _mm_srli_epi32(_mm_slli_epi32(x,1),24);}
static inline __m128i fa_test_iszero(__m128i x){return _mm_cmpeq_epi32(_mm_slli_epi32(x,1),_mm_setzero_si128());}
static inline __m128i fa_test_plain0(__m128i x){__m128i e=fa_test_bexp(x);return _mm_or_si128(_mm_and_si128(_mm_cmpgt_epi32(e,_mm_setzero_si128()),_mm_cmpgt_epi32(_mm_set1_epi32(255),e)),fa_test_iszero(x));}
static inline __m128i fa_test_trunc0(__m256d d,__m128i* ok){
    const __m256i u=_mm256_castpd_si256(d);
    const __m256i az=_mm256_cmpeq_epi64(_mm256_slli_epi64(u,1),_mm256_setzero_si256());
    const __m256i e=_mm256_sub_epi64(_mm256_and_si256(_mm256_srli_epi64(u,52),_mm256_set1_epi64x(0x7ff)),_mm256_set1_epi64x(1023));
    const __m256i good=_mm256_andnot_si256(_mm256_or_si256(_mm256_cmpgt_epi64(_mm256_set1_epi64x(-126),e),_mm256_cmpgt_epi64(e,_mm256_set1_epi64x(127))),_mm256_set1_epi64x(-1));
    *ok=fa_test_narrow(_mm256_or_si256(good,az));
    __m128i zm=fa_test_narrow(az);
    const __m256d t=_mm256_castsi256_pd(_mm256_and_si256(u,_mm256_set1_epi64x(~0x1fffffffll)));
    return _mm_andnot_si128(_mm_and_si128(zm,_mm_set1_epi32((int)0x80000000u)),_mm_castps_si128(_mm256_cvtpd_ps(t)));
}
/* Production scalar fast attempt, before its integer fallback. */
static inline uint32_t old_lane(uint32_t x,uint32_t y){
    unsigned ex=(x>>23)&255u,ey=(y>>23)&255u;
    if(ex-1u<254u&&ey-1u<254u){
        int d=(int)ex-(int)ey;
        if(d>=-29&&d<=29){
            float a,b;memcpy(&a,&x,4);memcpy(&b,&y,4);
            double z=(double)a+(double)b;uint64_t u;memcpy(&u,&z,8);
            int e=(int)((u>>52)&0x7ffu)-1023;
            if(e>=-126&&e<=127)return (uint32_t)(u>>32&0x80000000u)|((uint32_t)(e+127)<<23)|((uint32_t)(u>>29)&0x7fffffu);
        }
    }
    return ref_lane(x,y);
}
static __attribute__((noinline,cold)) __m128i old_fix(__m128i r,int mask,__m128i x,__m128i y){
    uint32_t out[4],a[4],b[4];memcpy(out,&r,16);memcpy(a,&x,16);memcpy(b,&y,16);
    for(int i=0;i<4;i++)if(!(mask>>i&1))out[i]=old_lane(a[i],b[i]);
    memcpy(&r,out,16);return r;
}
static inline __m128i old_add(__m128i x,__m128i y){
    const __m128i gap=_mm_cmpgt_epi32(_mm_set1_epi32(30),_mm_abs_epi32(_mm_sub_epi32(fa_test_bexp(x),fa_test_bexp(y))));
    const __m128i pre=_mm_and_si128(_mm_and_si128(fa_test_plain0(x),fa_test_plain0(y)),_mm_or_si128(gap,_mm_or_si128(fa_test_iszero(x),fa_test_iszero(y))));
    __m128i ok;
    __m128i r=fa_test_trunc0(_mm256_add_pd(_mm256_cvtps_pd(_mm_castsi128_ps(x)),_mm256_cvtps_pd(_mm_castsi128_ps(y))),&ok);
    int mask=_mm_movemask_ps(_mm_castsi128_ps(_mm_and_si128(ok,pre)));
    return mask==15?r:old_fix(r,mask,x,y);
}
/* Same ordinary fast path; replace only its cold fixup. */
static __attribute__((noinline,cold)) __m128i hybrid_fix(__m128i x,__m128i y){return spu_avx2_fa_exact(x,y);}
static inline __m128i hybrid_add(__m128i x,__m128i y){
    const __m128i gap=_mm_cmpgt_epi32(_mm_set1_epi32(30),_mm_abs_epi32(_mm_sub_epi32(fa_test_bexp(x),fa_test_bexp(y))));
    const __m128i pre=_mm_and_si128(_mm_and_si128(fa_test_plain0(x),fa_test_plain0(y)),_mm_or_si128(gap,_mm_or_si128(fa_test_iszero(x),fa_test_iszero(y))));
    __m128i ok;
    __m128i r=fa_test_trunc0(_mm256_add_pd(_mm256_cvtps_pd(_mm_castsi128_ps(x)),_mm256_cvtps_pd(_mm_castsi128_ps(y))),&ok);
    int mask=_mm_movemask_ps(_mm_castsi128_ps(_mm_and_si128(ok,pre)));
    return mask==15?r:hybrid_fix(x,y);
}
static uint32_t rng=0x8be313f9u;
static uint32_t fa_test_next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static __m128i pack4(const uint32_t a[4]){__m128i v;memcpy(&v,a,16);return v;}
static int fa_test_equal(__m128i a,__m128i b){return _mm_movemask_epi8(_mm_cmpeq_epi8(a,b))==65535;}
#ifndef SPU_ADD_BENCH
static uint64_t checks;
/* Preserve MXCSR, including sticky flags, in the new integer fixup.
 * Prevent motion of the exact conversion across the two observations. */
static __attribute__((noinline)) __m128i checked_exact(__m128i x,__m128i y){
    unsigned before=_mm_getcsr();
    __asm__ volatile("" : "+x"(x), "+x"(y) :: "memory");
    __m128i v=spu_avx2_fa_exact(x,y);
    __asm__ volatile("" : "+x"(v) :: "memory");
    assert(_mm_getcsr()==before);
    return v;
}
static void fa_test_check(__m128i a,__m128i b){
    uint32_t x[4],y[4],r[4],got[4];memcpy(x,&a,16);memcpy(y,&b,16);
    for(unsigned sub=0;sub<2;sub++){
        __m128i yy=_mm_xor_si128(b,_mm_set1_epi32(sub?(int)0x80000000u:0));
        for(unsigned i=0;i<4;i++)r[i]=ref_lane(x[i],y[i]^(sub<<31));
        __m128i v=checked_exact(a,yy);
        if(!fa_test_equal(v,pack4(r))){memcpy(got,&v,16);for(unsigned i=0;i<4;i++)fprintf(stderr,"%08x %08x sub=%u got=%08x want=%08x\n",x[i],y[i],sub,got[i],r[i]);assert(0);}
        assert(fa_test_equal(v,old_add(a,yy)));assert(fa_test_equal(v,hybrid_add(a,yy)));checks+=12;
#if defined(SPU_ADD_PRODUCTION_WRAPPER)
        u128 ga,gb,gr;memcpy(&ga,&a,16);memcpy(&gb,&b,16);
        gr=sub?spu_fs(ga,gb):spu_fa(ga,gb);
        __m128i native;memcpy(&native,&gr,16);
        assert(fa_test_equal(v,native));checks+=4;
#endif
    }
}
static __attribute__((noinline)) int run_tests(void){
    const unsigned mxcsr=_mm_getcsr();
    const uint32_t f[]={0,1,0x7ffffe,0x7fffff,2,0x3fffff,0x400000};
    for(unsigned round=0;round<4;round++)for(unsigned flush=0;flush<2;flush++){
        _mm_setcsr((mxcsr&~0xe040u)|(round<<13)|(flush?0x8040u:0));
        unsigned nf=round==0&&!flush?7u:4u;
        for(unsigned ex=0;ex<256;ex++)for(unsigned ey=0;ey<256;ey++)for(unsigned k=0;k<nf;k++)for(unsigned l=0;l<nf;l++){
            uint32_t a=(ex<<23)|f[k],b=(ey<<23)|f[l];
            fa_test_check(_mm_setr_epi32((int)a,(int)a,(int)(a|0x80000000u),(int)(a|0x80000000u)),_mm_setr_epi32((int)b,(int)(b|0x80000000u),(int)b,(int)(b|0x80000000u)));
        }
        for(unsigned n=0;n<100000;n++){
            uint32_t a[4],b[4];for(unsigned i=0;i<4;i++){a[i]=fa_test_next();b[i]=fa_test_next();if(n%3==0)b[i]=a[i]^(0x80000000u|(fa_test_next()&0x7fu));else if(n%3==1)b[i]=(b[i]&0x807fffffu)|(a[i]&0x7f800000u);}
            fa_test_check(pack4(a),pack4(b));
        }
    }
    _mm_setcsr(mxcsr);printf("PASS: %llu differential lane comparisons\n",(unsigned long long)checks);return 0;
}
__attribute__((target("sse2,no-sse3,no-ssse3,no-sse4.1,no-sse4.2,no-avx,no-avx2")))
int main(void){if(!__builtin_cpu_supports("avx2")){puts("SKIP: AVX2 unavailable");return 77;}return run_tests();}
#else
#include <time.h>
#define N 256u
#define ROUNDS 2000000u
static __m128i av[N],bv[N];static volatile uint32_t sink;
#define RUN(n,op) static __attribute__((noinline)) __m128i run_##n(void){ \
    __m128i a0=_mm_setzero_si128(),a1=a0,a2=a0,a3=a0; \
    for(unsigned i=0;i<ROUNDS;i+=4){unsigned k=i&(N-1); \
        a0=_mm_add_epi32(a0,op(av[k],bv[k]));a1=_mm_add_epi32(a1,op(av[k+1],bv[k+1])); \
        a2=_mm_add_epi32(a2,op(av[k+2],bv[k+2]));a3=_mm_add_epi32(a3,op(av[k+3],bv[k+3])); \
        __asm__ volatile("":::"memory");}return _mm_add_epi32(_mm_add_epi32(a0,a1),_mm_add_epi32(a2,a3));}
RUN(old,old_add) RUN(new,hybrid_add)
#define CHAIN(n,op) static __attribute__((noinline)) __m128i run_##n(void){ \
    __m128i x=av[0];for(unsigned i=0;i<ROUNDS;i++){unsigned k=i&(N-1);x=op(x,bv[k]); \
        x=_mm_xor_si128(x,av[k]);}return x;}
CHAIN(old_chain,old_add) CHAIN(new_chain,hybrid_add)
#define NORMAL_CHAIN(n,op) static __attribute__((noinline)) __m128i run_##n(void){ \
    __m128i x=av[0];for(unsigned i=0;i<ROUNDS;i++){unsigned k=i&(N-1);x=op(x,bv[k]); \
        x=_mm_or_si128(_mm_and_si128(_mm_xor_si128(x,av[k]),_mm_set1_epi32((int)0x807fffffu)),_mm_set1_epi32(127u<<23));}return x;}
NORMAL_CHAIN(old_normal,old_add) NORMAL_CHAIN(new_normal,hybrid_add)
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(__m128i(*f)(void),__m128i ref){double t=now();__m128i r=f();double dt=now()-t;assert(fa_test_equal(r,ref));sink=(uint32_t)_mm_cvtsi128_si32(r);return dt*1e9/ROUNDS;}
int main(void){
    /* mode: nearby normals, nearby normals/zeros, wide normal exponent
     * spread, arbitrary words. dep: independent, XOR-feedback (can create
     * any exponent), exponent-constrained feedback (ordinary inputs). */
    for(unsigned mode=0;mode<4;mode++){
        for(unsigned i=0;i<N;i++){
            uint32_t a[4],b[4];for(unsigned j=0;j<4;j++){
                a[j]=fa_test_next();b[j]=fa_test_next();
                if(mode<2){a[j]=(a[j]&0x807fffffu)|((120u+fa_test_next()%15u)<<23);b[j]=(b[j]&0x807fffffu)|((120u+fa_test_next()%15u)<<23);if(mode==1&&fa_test_next()%4==0)b[j]&=0x80000000u;}
                else if(mode==2){a[j]=(a[j]&0x807fffffu)|((100u+fa_test_next()%56u)<<23);b[j]=(b[j]&0x807fffffu)|((100u+fa_test_next()%56u)<<23);}
            }av[i]=pack4(a);bv[i]=pack4(b);
        }
        for(unsigned dep=0;dep<(mode<2?3u:2u);dep++){
            __m128i(*old)(void)=dep==2?run_old_normal:dep==1?run_old_chain:run_old;__m128i(*new)(void)=dep==2?run_new_normal:dep==1?run_new_chain:run_new;
            __m128i ref=old();assert(fa_test_equal(ref,new()));
            for(unsigned p=0;p<7;p++){double v[2];for(unsigned j=0;j<2;j++){unsigned k=(p+j)&1;v[k]=bench(k?new:old,ref);}printf("%u %u %u %.3f %.3f\n",mode,dep,p,v[0],v[1]);}
        }
    }return 0;
}
#endif
