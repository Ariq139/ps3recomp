#ifndef PS3RECOMP_SPU_SSE_ESTIMATES_H
#define PS3RECOMP_SPU_SSE_ESTIMATES_H
/* Included by spu_helpers.h after the exact scalar implementations and
 * measured LUTs. SSE2 integer operations, no approximate IEEE reciprocal,
 * variable ISA dispatch or global host FP-mode changes. */
#include <emmintrin.h>
static inline __m128i spu__se_load(u128 a) { __m128i r;memcpy(&r,&a,16);return r; }
static inline u128 spu__se_store(__m128i a) {u128 r;memcpy(&r,&a,16);return r;}
static inline __m128i spu__se_sel(__m128i mask,__m128i yes,__m128i no)
{
    return _mm_or_si128(_mm_and_si128(mask,yes),_mm_andnot_si128(mask,no));
}
static inline __m128i spu__se_ugt(__m128i a,__m128i b)
{
    const __m128i sign=_mm_set1_epi32((int)0x80000000u);
    return _mm_cmpgt_epi32(_mm_xor_si128(a,sign),_mm_xor_si128(b,sign));
}
static inline __m128i spu__se_mul32(__m128i a,__m128i b)
{
    const __m128i even=_mm_mul_epu32(a,b);
    const __m128i odd=_mm_mul_epu32(_mm_srli_si128(a,4),_mm_srli_si128(b,4));
    return _mm_unpacklo_epi32(_mm_shuffle_epi32(even,_MM_SHUFFLE(2,0,2,0)),
                              _mm_shuffle_epi32(odd,_MM_SHUFFLE(2,0,2,0)));
}
static inline u128 spu_fi(u128 a,u128 b)
{
    const __m128i zero=_mm_setzero_si128(),est=spu__se_load(b);
    const __m128i y=_mm_and_si128(spu__se_load(a),_mm_set1_epi32(0x7FFFF));
    const __m128i exp=_mm_and_si128(_mm_srli_epi32(est,23),_mm_set1_epi32(255));
    const __m128i base=_mm_slli_epi32(_mm_and_si128(_mm_srli_epi32(est,10),_mm_set1_epi32(0x1FFF)),19);
    const __m128i sy=spu__se_mul32(_mm_and_si128(est,_mm_set1_epi32(0x3FF)),y);
    const __m128i borrow=spu__se_ugt(sy,base);
    const __m128i delta=_mm_sub_epi32(base,sy);
    const __m128i frac=_mm_and_si128(spu__se_sel(borrow,_mm_srli_epi32(delta,8),
        _mm_srli_epi32(delta,9)),_mm_set1_epi32(0x7FFFFF));
    const __m128i e2=_mm_add_epi32(exp,borrow);
    const __m128i out=_mm_or_si128(_mm_and_si128(est,_mm_set1_epi32((int)0x80000000u)),
                                  _mm_or_si128(_mm_slli_epi32(e2,23),frac));
    return spu__se_store(_mm_andnot_si128(_mm_or_si128(_mm_cmpeq_epi32(exp,zero),
        _mm_cmpeq_epi32(e2,zero)),out));
}
static inline __m128i spu__se_lut(const uint32_t* tbl,__m128i index)
{
    uint32_t lane[4];memcpy(lane,&index,16);
    return _mm_setr_epi32((int)tbl[lane[0]],(int)tbl[lane[1]],
                          (int)tbl[lane[2]],(int)tbl[lane[3]]);
}
static inline u128 spu_frest(u128 a)
{
    const __m128i x=spu__se_load(a),zero=_mm_setzero_si128();
    const __m128i exp=_mm_and_si128(_mm_srli_epi32(x,23),_mm_set1_epi32(255));
    const __m128i idx=_mm_and_si128(_mm_srli_epi32(x,18),_mm_set1_epi32(31));
    const __m128i frac=_mm_and_si128(spu__se_lut(spu_frest_fraction_lut,idx),_mm_set1_epi32(0x7FFFFF));
    __m128i e=_mm_andnot_si128(_mm_cmpgt_epi32(exp,_mm_set1_epi32(252)),
                               _mm_sub_epi32(_mm_set1_epi32(253),exp));
    e=spu__se_sel(_mm_cmpeq_epi32(exp,zero),_mm_set1_epi32(255),e);
    return spu__se_store(_mm_or_si128(_mm_and_si128(x,_mm_set1_epi32((int)0x80000000u)),
                                     _mm_or_si128(_mm_slli_epi32(e,23),frac)));
}
static inline u128 spu_frsqest(u128 a)
{
    const __m128i x=spu__se_load(a),zero=_mm_setzero_si128();
    const __m128i exp=_mm_and_si128(_mm_srli_epi32(x,23),_mm_set1_epi32(255));
    const __m128i idx=_mm_and_si128(_mm_srli_epi32(x,18),_mm_set1_epi32(63));
    const __m128i frac=_mm_and_si128(spu__se_lut(spu_frsqest_fraction_lut,idx),_mm_set1_epi32(0x7FFFFF));
    __m128i e=_mm_sub_epi32(_mm_set1_epi32(190),_mm_srli_epi32(_mm_add_epi32(exp,_mm_set1_epi32(1)),1));
    e=spu__se_sel(_mm_cmpeq_epi32(exp,zero),_mm_set1_epi32(255),e);
    return spu__se_store(_mm_or_si128(_mm_slli_epi32(e,23),frac));
}
/* SSE2 lacks per-lane shifts: compose exact constant-count stages, then
 * zero counts >=32. The caller only supplies nonnegative counts. */
static inline __m128i spu__se_shift(__m128i x,__m128i n,int left)
{
#define SPU_SE_STAGE(k) do { \
    const __m128i bit=_mm_set1_epi32(k); \
    const __m128i mask=_mm_cmpeq_epi32(_mm_and_si128(n,bit),bit); \
    x=spu__se_sel(mask,left?_mm_slli_epi32(x,k):_mm_srli_epi32(x,k),x); \
} while(0)
    SPU_SE_STAGE(1);SPU_SE_STAGE(2);SPU_SE_STAGE(4);SPU_SE_STAGE(8);SPU_SE_STAGE(16);
#undef SPU_SE_STAGE
    return _mm_andnot_si128(_mm_cmpgt_epi32(n,_mm_set1_epi32(31)),x);
}
static inline __m128i spu__se_cfl(u128 a,int i8,int uns)
{
    const __m128i zero=_mm_setzero_si128(),x=spu__se_load(a);
    const __m128i be=_mm_and_si128(_mm_srli_epi32(x,23),_mm_set1_epi32(255));
    const __m128i m=_mm_andnot_si128(_mm_cmpeq_epi32(be,zero),
        _mm_or_si128(_mm_and_si128(x,_mm_set1_epi32(0x7FFFFF)),_mm_set1_epi32(0x800000)));
    const __m128i sh=_mm_add_epi32(be,_mm_set1_epi32(23-(i8&255)));
    const __m128i negsh=_mm_srai_epi32(sh,31);
    const __m128i left=_mm_andnot_si128(negsh,sh);
    const __m128i right=_mm_and_si128(negsh,_mm_sub_epi32(zero,sh));
    __m128i v=spu__se_sel(negsh,spu__se_shift(m,right,0),spu__se_shift(m,left,1));
    const __m128i neg=_mm_srai_epi32(x,31);
    if(uns)return _mm_andnot_si128(neg,_mm_or_si128(v,_mm_cmpgt_epi32(sh,_mm_set1_epi32(8))));
    v=_mm_sub_epi32(_mm_xor_si128(v,neg),neg);
    return spu__se_sel(_mm_cmpgt_epi32(sh,_mm_set1_epi32(7)),
                      _mm_xor_si128(_mm_set1_epi32(0x7FFFFFFF),neg),v);
}
static inline u128 spu_cflts(u128 a,int i8){return spu__se_store(spu__se_cfl(a,i8,0));}
static inline u128 spu_cfltu(u128 a,int i8){return spu__se_store(spu__se_cfl(a,i8,1));}
static inline __m128i spu__se_narrow(__m128i lo,__m128i hi)
{
    return _mm_unpacklo_epi64(_mm_shuffle_epi32(lo,_MM_SHUFFLE(2,0,2,0)),
                              _mm_shuffle_epi32(hi,_MM_SHUFFLE(2,0,2,0)));
}
static inline u128 spu__se_cxflt(u128 a,int i8,int uns)
{
    const __m128i v=spu__se_load(a),zero=_mm_setzero_si128();
    const __m128i sign=uns?zero:_mm_and_si128(v,_mm_set1_epi32((int)0x80000000u));
    const __m128i cv=uns?_mm_xor_si128(v,_mm_set1_epi32((int)0x80000000u)):v;
    __m128d lo=_mm_cvtepi32_pd(cv),hi=_mm_cvtepi32_pd(_mm_srli_si128(cv,8));
    if(uns){lo=_mm_add_pd(lo,_mm_set1_pd(2147483648.0));hi=_mm_add_pd(hi,_mm_set1_pd(2147483648.0));}
    else {lo=_mm_andnot_pd(_mm_set1_pd(-0.0),lo);hi=_mm_andnot_pd(_mm_set1_pd(-0.0),hi);}
    const __m128i u=_mm_castpd_si128(lo),w=_mm_castpd_si128(hi);
    const __m128i exponent=_mm_and_si128(spu__se_narrow(_mm_srli_epi64(u,52),
        _mm_srli_epi64(w,52)),_mm_set1_epi32(2047));
    const __m128i frac=_mm_and_si128(spu__se_narrow(_mm_srli_epi64(u,29),_mm_srli_epi64(w,29)),
                                    _mm_set1_epi32(0x7FFFFF));
    const __m128i biased=_mm_add_epi32(exponent,_mm_set1_epi32((i8&255)-28-1023));
    __m128i out=_mm_or_si128(sign,_mm_or_si128(_mm_slli_epi32(biased,23),frac));
    out=spu__se_sel(_mm_cmpgt_epi32(biased,_mm_set1_epi32(255)),
                    _mm_or_si128(sign,_mm_set1_epi32(0x7FFFFFFF)),out);
    return spu__se_store(_mm_andnot_si128(_mm_or_si128(_mm_cmpgt_epi32(_mm_set1_epi32(1),biased),
        _mm_cmpeq_epi32(v,zero)),out));
}
static inline u128 spu_csflt(u128 a,int i8){return spu__se_cxflt(a,i8,0);}
static inline u128 spu_cuflt(u128 a,int i8){return spu__se_cxflt(a,i8,1);}
#endif
