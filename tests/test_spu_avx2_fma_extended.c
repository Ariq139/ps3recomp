/* Exact extended-input FMA against the existing integer reference and
 * previous AVX2 packed path. Standalone fixture; no guest code execution. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#ifdef SPU_FMA_EXTENDED_PRODUCTION_WRAPPER
#include "../runtime/spu/spu_helpers.h"
#include "spu_ls_watch_fixture.h"
#ifndef PS3RECOMP_SPU_AVX2_FMA_EXTENDED_H
#error "Production wrapper fixture must exercise the new AVX2 path"
#endif
#else
#include "../runtime/spu/spu_avx2_fma_extended.h"
#endif

typedef union { uint32_t u32[4]; __m128i v; } vec;
#ifndef SPU_FMA_EXTENDED_PRODUCTION_WRAPPER
static inline uint32_t spu__sf_pack(uint32_t sign, unsigned __int128 sig, int e2) {
    const uint64_t hi = (uint64_t)(sig >> 64), lo = (uint64_t)sig;
    const int top = hi ? 127 - __builtin_clzll(hi) : 63 - __builtin_clzll(lo);   /* sig in [2^top, 2^(top+1)) */
    const int biased = top + e2 + 127;
    if (biased > 255) return sign | 0x7FFFFFFFu;
    if (biased < 1)   return 0;
    const uint32_t m24 = top >= 23 ? (uint32_t)(sig >> (top - 23)) : (uint32_t)(sig << (23 - top));
    return sign | ((uint32_t)biased << 23) | (m24 & 0x7FFFFFu);
}
static inline int spu__sf_split(uint32_t x, uint32_t* sig, int* e2) {
    const uint32_t be = (x >> 23) & 0xFFu;
    if (!be) return 0;
    *sig = (x & 0x7FFFFFu) | 0x800000u;
    *e2 = (int)be - 150;                                   /* -127 bias, -23 for the integer sig */
    return 1;
}
static inline uint32_t spu__sf_sum(uint32_t s1, uint64_t m1, int e1, uint32_t s2, uint64_t m2, int e2) {
    if (e1 < e2) { uint32_t ts = s1; s1 = s2; s2 = ts; uint64_t tm = m1; m1 = m2; m2 = tm; int te = e1; e1 = e2; e2 = te; }
    const int d = e1 - e2;                                 /* term 1 has the higher exponent */
    if (d > 79) {                                          /* term 2 < 2^(e1-31): below term 1's last bit */
        if (s1 == s2) return spu__sf_pack(s1, m1, e1);
        return spu__sf_pack(s1, ((unsigned __int128)m1 << 1) - 1, e1 - 1);
    }
    const unsigned __int128 a = (unsigned __int128)m1 << d, b = m2;   /* both at 2^e2, < 2^127 */
    if (s1 == s2) return spu__sf_pack(s1, a + b, e2);
    if (a == b) return 0;
    return a > b ? spu__sf_pack(s1, a - b, e2) : spu__sf_pack(s2, b - a, e2);
}
static inline uint32_t spu__fma_lane(uint32_t x, uint32_t y, uint32_t z, uint32_t negp, uint32_t negc) {
    uint32_t mx, my, mz; int ex, ey, ez;
    const int np = spu__sf_split(x, &mx, &ex) & spu__sf_split(y, &my, &ey);
    const int nz = spu__sf_split(z, &mz, &ez);
    const uint32_t sp = ((x ^ y) & 0x80000000u) ^ negp, sz = (z & 0x80000000u) ^ negc;
    if (!np) return nz ? (sz | (z & 0x7FFFFFFFu)) : 0;
    const uint64_t p = (uint64_t)mx * my;
    if (!nz) return spu__sf_pack(sp, p, ex + ey);
    return spu__sf_sum(sp, p, ex + ey, sz, mz, ez);
}
static inline int spu__sf_plain(uint32_t x) { const uint32_t e = (x >> 23) & 0xFFu; return e - 1u < 254u; }
static inline float spu__sf_f(uint32_t x) { float f; memcpy(&f, &x, 4); return f; }
static inline uint32_t spu__sf_from_d(double d, int boundary_check) {
    uint64_t u; memcpy(&u, &d, 8);
    const int e = (int)((u >> 52) & 0x7FFu) - 1023;
    if (e < -126 || e > 127) return 0;
    if (boundary_check && !(u & 0x1FFFFFFFull)) return 0;
    return (uint32_t)(u >> 32 & 0x80000000u) | ((uint32_t)(e + 127) << 23) | (uint32_t)((u >> 29) & 0x7FFFFFu);
}
static inline uint32_t spu__fma_fast(uint32_t x, uint32_t y, uint32_t z, uint32_t negp, uint32_t negc) {
    if (!spu__sf_plain(x) || !spu__sf_plain(y) || !spu__sf_plain(z)) return 0;
    const double p = (double)spu__sf_f(x ^ negp) * (double)spu__sf_f(y);      /* exact */
    return spu__sf_from_d(fma(1.0, p, (double)spu__sf_f(z ^ negc)), 1);
}
static inline uint32_t spu__fma_any(uint32_t x, uint32_t y, uint32_t z, uint32_t np, uint32_t nc) {
    const uint32_t f = spu__fma_fast(x, y, z, np, nc); return f ? f : spu__fma_lane(x, y, z, np, nc); }
#endif
static inline __m128i plain0(__m128i x) {
    const __m128i e = _mm_srli_epi32(_mm_slli_epi32(x, 1), 24);
    return _mm_or_si128(_mm_and_si128(_mm_cmpgt_epi32(e, _mm_setzero_si128()), _mm_cmpgt_epi32(_mm_set1_epi32(255), e)),
                        _mm_cmpeq_epi32(_mm_slli_epi32(x, 1), _mm_setzero_si128()));
}
/* Mirror the previous packed AVX2 wrapper, including the cold noinline fixup
 * and the same admission checks. Sign changes happen before both paths. */
static __attribute__((noinline,cold)) __m128i old_fix(__m128i r,__m128i ok,__m128i a,__m128i b,__m128i c)
{
    const int m = _mm_movemask_ps(_mm_castsi128_ps(ok));
    vec x={.v=a},y={.v=b},z={.v=c},out={.v=r};
    for (int i=0;i<4;i++) if (!(m>>i&1)) out.u32[i]=spu__fma_any(x.u32[i],y.u32[i],z.u32[i],0,0);
    return out.v;
}
static inline __m128i old_fma(__m128i a,__m128i b,__m128i c)
{
    const __m256d p=_mm256_mul_pd(_mm256_cvtps_pd(_mm_castsi128_ps(a)),_mm256_cvtps_pd(_mm_castsi128_ps(b)));
    __m128i ok; const __m128i r=spu_avx2_pack_fma(p,_mm256_cvtps_pd(_mm_castsi128_ps(c)),&ok);
    ok=_mm_and_si128(ok,_mm_and_si128(_mm_and_si128(plain0(a),plain0(b)),plain0(c)));
    return _mm_movemask_ps(_mm_castsi128_ps(ok))==15?r:old_fix(r,ok,a,b,c);
}
#define new_fma spu_avx2_fma_full
static uint32_t rng=0x8ec3b362u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static inline int equal(__m128i a,__m128i b){return _mm_movemask_epi8(_mm_cmpeq_epi8(a,b))==65535;}
#ifndef SPU_FMA_EXTENDED_BENCH
static inline __m128i randomv(void){vec v;for(unsigned i=0;i<4;i++)v.u32[i]=next();return v.v;}
static unsigned long long checks;
static void check(__m128i a,__m128i b,__m128i c){
    vec x={.v=a},y={.v=b},z={.v=c},ref;
    for(unsigned op=0;op<3;op++){
        unsigned np=op==2?0x80000000u:0,nc=op==1?0x80000000u:0;
        __m128i aa=_mm_xor_si128(a,_mm_set1_epi32((int)np)),cc=_mm_xor_si128(c,_mm_set1_epi32((int)nc));
        for(unsigned i=0;i<4;i++)ref.u32[i]=spu__fma_lane(x.u32[i],y.u32[i],z.u32[i],np,nc);
        const __m128i v=spu_avx2_fma_extended(aa,b,cc);
        if(!equal(v,ref.v)){
            vec got={.v=v};for(unsigned i=0;i<4;i++)fprintf(stderr,"%08x %08x %08x op %u got %08x ref %08x\n",x.u32[i],y.u32[i],z.u32[i],op,got.u32[i],ref.u32[i]);
            assert(0);
        }
        assert(equal(old_fma(aa,b,cc),ref.v));
        assert(equal(new_fma(aa,b,cc),ref.v));
        checks+=12;
#ifdef SPU_FMA_EXTENDED_PRODUCTION_WRAPPER
        u128 A,B,C,got; memcpy(&A,&a,16);memcpy(&B,&b,16);memcpy(&C,&c,16);
        if(op==0)got=spu_fma(A,B,C);else if(op==1)got=spu_fms(A,B,C);else got=spu_fnms(A,B,C);
        assert(!memcmp(&got,&ref,16));checks+=4;
#endif
    }
}
static __attribute__((noinline)) int run_tests(void){
    unsigned csr=_mm_getcsr();
    const uint32_t fracs[]={0,1,2,0x3fffff,0x400000,0x7ffffe,0x7fffff};
    /* Every multiplicand exponent pair with selected addend exponents;
     * four rounding modes and both FTZ/DAZ settings. */
    for(unsigned mode=0;mode<8;mode++){
        unsigned control=(csr&~0xe040u)|((mode&3u)<<13)|((mode&4u)?0x8040u:0);
        _mm_setcsr(control);
        for(unsigned ea=0;ea<256;ea++)for(unsigned eb=0;eb<256;eb++){
            const unsigned es[]={0,1,2,126,127,128,253,254,255,(ea+eb-127u)&255u,(ea+eb-128u)&255u};
            for(unsigned k=0;k<sizeof(es)/sizeof(es[0]);k++){
                vec a,b,c;for(unsigned i=0;i<4;i++){
                    a.u32[i]=(ea<<23)|fracs[next()%7]|(next()&0x80000000u);
                    b.u32[i]=(eb<<23)|fracs[next()%7]|(next()&0x80000000u);
                    c.u32[i]=(es[k]<<23)|fracs[next()%7]|(next()&0x80000000u);
                }check(a.v,b.v,c.v);
            }
        }
        for(unsigned j=0;j<100000;j++){
            vec a={.v=randomv()},b={.v=randomv()},c={.v=randomv()};
            for(unsigned i=0;i<4;i++){
                if((j&3u)==0)b.u32[i]=0x3f800000u;
                if((j&7u)==0)c.u32[i]=a.u32[i]^0x80000000u;
                if((j&7u)==1)a.u32[i]=(a.u32[i]&0x807fffffu)|0x7f800000u;
                if((j&7u)==2)b.u32[i]&=0x807fffffu;
            }check(a.v,b.v,c.v);
        }
        assert((_mm_getcsr()&~63u)==(control&~63u));
    }
    _mm_setcsr(csr);printf("PASS: %llu differential lane comparisons\n",checks);return 0;
}
__attribute__((target("sse2,no-sse3,no-ssse3,no-sse4.1,no-sse4.2,no-avx,no-avx2")))
int main(void){if(!__builtin_cpu_supports("avx2")){puts("SKIP: AVX2 unavailable");return 77;}return run_tests();}
#else
#include <time.h>
#define N 256u
#define ROUNDS 2000000u
static __m128i av[N],bv[N],cv[N];
static volatile uint32_t sink;
#define RUN(n) static __attribute__((noinline)) __m128i run_##n(void){ \
    __m128i acc0=_mm_setzero_si128(),acc1=acc0,acc2=acc0,acc3=acc0; \
    for(unsigned i=0;i<ROUNDS;i+=4){unsigned k=i&(N-1); \
        acc0=_mm_add_epi32(acc0,n##_fma(av[k],bv[k],cv[k])); \
        acc1=_mm_add_epi32(acc1,n##_fma(av[k+1],bv[k+1],cv[k+1])); \
        acc2=_mm_add_epi32(acc2,n##_fma(av[k+2],bv[k+2],cv[k+2])); \
        acc3=_mm_add_epi32(acc3,n##_fma(av[k+3],bv[k+3],cv[k+3])); \
        __asm__ volatile("":::"memory"); }return _mm_add_epi32(_mm_add_epi32(acc0,acc1),_mm_add_epi32(acc2,acc3));}
RUN(old) RUN(new)
/* Dependent chains: feed the previous result back as the first operand,
 * keeping its sign/fraction but imposing the next input's exponent. */
#define CHAIN(n) static __attribute__((noinline)) __m128i chain_##n(void){ \
    __m128i x=av[0]; \
    for(unsigned i=0;i<ROUNDS;i++){unsigned k=i&(N-1); \
        x=_mm_or_si128(_mm_and_si128(x,_mm_set1_epi32((int)0x807fffffu)), \
            _mm_and_si128(av[k],_mm_set1_epi32(0x7f800000))); \
        x=n##_fma(x,bv[k],cv[k]); }return x;}
CHAIN(old) CHAIN(new)
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(__m128i(*f)(void),__m128i ref){double t=now();__m128i r=f();double dt=now()-t;assert(equal(r,ref));sink=(uint32_t)_mm_cvtsi128_si32(r);return dt*1e9/ROUNDS;}
static uint32_t ordinary(void){return (next()&0x807fffffu)|((110u+next()%36u)<<23);}
int main(void){
    for(unsigned kind=0;kind<8;kind++){
        for(unsigned k=0;k<N;k++){
            vec a,b,c;for(unsigned i=0;i<4;i++){
                a.u32[i]=ordinary();b.u32[i]=ordinary();c.u32[i]=ordinary();
                if(kind>=1&&kind<=4&&i<kind){
                    unsigned which=next()%3;
                    uint32_t *w=which==0?&a.u32[i]:which==1?&b.u32[i]:&c.u32[i];
                    *w=(*w&0x807fffffu)|((next()&1u)?0x7f800000u:0u);
                }
                if(kind==5){a.u32[i]=next();b.u32[i]=next();c.u32[i]=next();}
                if(kind==6){a.u32[i]&=0x807fffffu;b.u32[i]&=0x807fffffu;}
                if(kind==7&&next()%4==0)c.u32[i]=0;
            }av[k]=a.v;bv[k]=b.v;cv[k]=c.v;
        }
        __m128i ref=run_old();assert(equal(run_new(),ref));
        __m128i(*f[2])(void)={run_old,run_new};
        for(unsigned p=0;p<7;p++){double v[2];for(unsigned j=0;j<2;j++){unsigned k=(p+j)&1u;v[k]=bench(f[k],ref);}printf("%u %u %.3f %.3f\n",kind,p,v[0],v[1]);}
        __m128i cref=chain_old();assert(equal(chain_new(),cref));
        __m128i(*g[2])(void)={chain_old,chain_new};
        for(unsigned p=0;p<7;p++){double v[2];for(unsigned j=0;j<2;j++){unsigned k=(p+j)&1u;v[k]=bench(g[k],cref);}printf("chain%u %u %.3f %.3f\n",kind,p,v[0],v[1]);}
    }return 0;
}
#endif
