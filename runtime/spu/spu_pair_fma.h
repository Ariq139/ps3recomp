#ifndef PS3RECOMP_SPU_PAIR_FMA_H
#define PS3RECOMP_SPU_PAIR_FMA_H
/* Included after the exact single-vector helpers. Two independent SPU
 * instructions, never a reassociated expression. No AVX-512 instruction
 * is executed until CPUID and OS XCR0 establish support. */
typedef struct { u128 first, second; } spu_fma_pair_result;

#if (defined(__x86_64__) || defined(__i386__)) && !defined(_MSC_VER) && \
    (defined(__clang__) || defined(__GNUC__)) && !defined(SPU_SCALAR_HELPERS)
#include <cpuid.h>
#include <immintrin.h>
#define SPU_PAIR_TARGET __attribute__((target("avx2,avx512f"),noinline,unused))

static inline int spu_fma_pair_available(void)
{
    static int cached=-1;
    int enabled=__atomic_load_n(&cached,__ATOMIC_ACQUIRE);
    if (enabled>=0) return enabled;
    unsigned a,b,c,d;
    enabled=0;
    const char* mode=getenv("SPU_PAIR_FMA");
    if ((!mode || strcmp(mode,"0")) && __get_cpuid_max(0,NULL)>=7) {
        __cpuid_count(1,0,a,b,c,d);
        if ((c & ((1u<<27)|(1u<<28)))==((1u<<27)|(1u<<28))) {
            __asm__ volatile("xgetbv":"=a"(a),"=d"(d):"c"(0));
            if ((a&0xe6u)==0xe6u) {
                __cpuid_count(7,0,a,b,c,d);
                enabled=(b&((1u<<5)|(1u<<16)))==((1u<<5)|(1u<<16));
            }
        }
    }
    __atomic_store_n(&cached,enabled,__ATOMIC_RELEASE);
    return enabled;
}

/* Same normal/zero input proof, exact double product, conditional boundary
 * test and result range as the single-vector AVX2 path. If any lane needs
 * the exceptional path, execute the two original helpers. */
static SPU_PAIR_TARGET int spu_fma_pair_try_avx512(
    spu_fma_pair_result* out,u128 a,u128 b,u128 c,u128 d,u128 e,u128 f,
    uint32_t negp,uint32_t negc)
{
    uint32_t xbits[8],ybits[8],zbits[8];
    memcpy(xbits,&a,16); memcpy(xbits+4,&d,16);
    memcpy(ybits,&b,16); memcpy(ybits+4,&e,16);
    memcpy(zbits,&c,16); memcpy(zbits+4,&f,16);
    __m256i x=_mm256_xor_si256(_mm256_loadu_si256((const __m256i*)xbits),_mm256_set1_epi32((int)negp));
    __m256i y=_mm256_loadu_si256((const __m256i*)ybits);
    __m256i z=_mm256_xor_si256(_mm256_loadu_si256((const __m256i*)zbits),_mm256_set1_epi32((int)negc));
    const __m256i values[3]={x,y,z};
    for (unsigned i=0;i<3;++i) {
        __m256i mag=_mm256_and_si256(values[i],_mm256_set1_epi32(0x7fffffff));
        __m256i exp=_mm256_and_si256(mag,_mm256_set1_epi32(0x7f800000));
        __m256i zero=_mm256_cmpeq_epi32(mag,_mm256_setzero_si256());
        __m256i sub=_mm256_andnot_si256(zero,_mm256_cmpeq_epi32(exp,_mm256_setzero_si256()));
        __m256i ext=_mm256_cmpeq_epi32(exp,_mm256_set1_epi32(0x7f800000));
        if (_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_or_si256(sub,ext)))) return 0;
    }
    /* Use all eight input words, not just the lower SPU vector. */
    const __m512d product=_mm512_mul_pd(_mm512_cvtps_pd(_mm256_castsi256_ps(x)),
                                        _mm512_cvtps_pd(_mm256_castsi256_ps(y)));
    const __m512d zz=_mm512_cvtps_pd(_mm256_castsi256_ps(z));
    const __m512d s=_mm512_add_pd(product,zz);
    const __m512i u=_mm512_castpd_si512(s);
    const __m512i exponent=_mm512_and_si512(_mm512_srli_epi64(u,52),_mm512_set1_epi64(0x7ff));
    const __mmask8 zero=_mm512_cmpeq_epi64_mask(
        _mm512_and_si512(u,_mm512_set1_epi64(0x7fffffffffffffffull)),_mm512_setzero_si512());
    const __mmask8 normal=_mm512_cmp_epu64_mask(exponent,_mm512_set1_epi64(897),_MM_CMPINT_GE) &
        _mm512_cmp_epu64_mask(exponent,_mm512_set1_epi64(1150),_MM_CMPINT_LE);
    if ((unsigned)(normal|zero)!=255u) return 0;
    const __mmask8 boundary=_mm512_cmpeq_epi64_mask(
        _mm512_and_si512(u,_mm512_set1_epi64(0x1fffffffull)),_mm512_setzero_si512());
    if (boundary) {
        const __mmask8 inexact=_mm512_cmp_pd_mask(_mm512_sub_pd(s,product),zz,_CMP_NEQ_UQ) |
            _mm512_cmp_pd_mask(_mm512_sub_pd(s,zz),product,_CMP_NEQ_UQ);
        if (boundary&inexact) return 0;
    }
    /* Normal binary64 lanes -> exact truncation, no host narrowing rounding. */
    const __m512i mag=_mm512_and_si512(
        _mm512_sub_epi64(_mm512_srli_epi64(u,29),_mm512_set1_epi64(896ull<<23)),
        _mm512_set1_epi64(0x7fffffffull));
    const __m512i sign=_mm512_and_si512(_mm512_srli_epi64(u,32),_mm512_set1_epi64(0x80000000ull));
    const __m512i packed=_mm512_maskz_mov_epi64((__mmask8)~zero,_mm512_or_si512(mag,sign));
    uint32_t bits[8];
    _mm256_storeu_si256((__m256i*)bits,_mm512_cvtepi64_epi32(packed));
    memcpy(&out->first,bits,16); memcpy(&out->second,bits+4,16);
    return 1;
}
#undef SPU_PAIR_TARGET
#define SPU_PAIR_HAS_TARGET 1
#else
static inline int spu_fma_pair_available(void) { return 0; }
#endif

/* op=0: a*b+c; op=1: a*b-c; op=2: c-a*b. Both destinations are
 * materialized by the caller only after both input sets have been read. */
static inline spu_fma_pair_result spu_fma_pair(unsigned op,u128 a,u128 b,u128 c,
                                                u128 d,u128 e,u128 f)
{
    spu_fma_pair_result out;
#if defined(SPU_PAIR_HAS_TARGET)
    if (spu_fma_pair_available() &&
        spu_fma_pair_try_avx512(&out,a,b,c,d,e,f,
            op==2?0x80000000u:0,op==1?0x80000000u:0)) return out;
#endif
    if (op==1) { out.first=spu_fms(a,b,c); out.second=spu_fms(d,e,f); }
    else if (op==2) { out.first=spu_fnms(a,b,c); out.second=spu_fnms(d,e,f); }
    else { out.first=spu_fma(a,b,c); out.second=spu_fma(d,e,f); }
    return out;
}
#endif
