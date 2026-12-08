/* Explicitly selected geometry experiments; original helpers are fallbacks. */
#ifndef PS3RECOMP_SPU_GEOMETRY_HELPERS_H
#define PS3RECOMP_SPU_GEOMETRY_HELPERS_H
#include "spu_helpers.h"
static inline int spu_geom_equal(u128 a,u128 b) {
#if SPU_X86
    __m128i x=_mm_xor_si128(spu__xl(a),spu__xl(b));
    return _mm_testz_si128(x,x);
#else
    return memcmp(&a,&b,16)==0;
#endif
}
static inline u128 spu_geom_mask(u128 a,u128 b,u128 c,u128 expected,u128 ma,u128 mb,u128 fill) {
#if SPU_X86
    if(spu_geom_equal(c,expected))
        return spu__xs(_mm_or_si128(_mm_or_si128(_mm_shuffle_epi8(spu__xl(a),spu__xl(ma)),
            _mm_shuffle_epi8(spu__xl(b),spu__xl(mb))),spu__xl(fill)));
#endif
    return spu_shufb(a,b,c);
}
#if SPU_X86
#define SPU_GEOM_WORD(a,b,c,src,imm,expected) \
    (spu_geom_equal((c),(expected))?spu__xs(_mm_shuffle_epi32(spu__xl(src),(imm))):spu_shufb((a),(b),(c)))
static inline __m128i spu_geom_word_pair(u128 a,u128 b,unsigned word) {
    __m128i x=word<2?_mm_unpacklo_epi32(spu__xl(a),spu__xl(b)):_mm_unpackhi_epi32(spu__xl(a),spu__xl(b));
    return word&1?_mm_srli_si128(x,8):x;
}
#else
#define SPU_GEOM_WORD(a,b,c,src,imm,expected) spu_shufb((a),(b),(c))
#endif
static inline u128 spu_geom_fuse(u128 a,u128 b,u128 m,u128 c,u128 d,u128 n,
    u128 em,u128 en,u128 ma,u128 mb,u128 mf,u128 na,u128 nb,u128 nf) {
#if SPU_X86
    if(spu_geom_equal(m,em)&&spu_geom_equal(n,en)) {
        __m128i x=_mm_or_si128(_mm_shuffle_epi8(spu__xl(a),spu__xl(ma)),_mm_shuffle_epi8(spu__xl(b),spu__xl(mb)));
        __m128i y=_mm_or_si128(_mm_shuffle_epi8(spu__xl(c),spu__xl(na)),_mm_shuffle_epi8(spu__xl(d),spu__xl(nb)));
        return spu__xs(_mm_or_si128(_mm_or_si128(x,y),_mm_or_si128(spu__xl(mf),spu__xl(nf))));
    }
#endif
    return spu_or(spu_shufb(a,b,m),spu_shufb(c,d,n));
}
static inline u128 spu_geom_pack(u128 a,u128 b,u128 m,u128 c,u128 d,u128 n,
                                  u128 em,u128 en,unsigned lo,unsigned hi) {
#if SPU_X86
    if(lo<4&&hi<4&&spu_geom_equal(m,em)&&spu_geom_equal(n,en))
        return spu__xs(_mm_unpacklo_epi64(spu_geom_word_pair(a,b,lo),spu_geom_word_pair(c,d,hi)));
#endif
    return spu_or(spu_shufb(a,b,m),spu_shufb(c,d,n));
}
/* No cross-word carry before the final iteration under the low-bit guard.
 * Return zero without mutation on any unproved input. Preserve last temporaries. */
static inline u128 spu_geom_qshr(u128 x,unsigned n) {
    u128 r;
    for(unsigned i=0;i<4;i++)
        r._u32[i]=n==32?(i?x._u32[i-1]:0):((x._u32[i]>>n)|(i?x._u32[i-1]<<(32-n):0));
    return r;
}
static inline unsigned spu_geom_divide(u128* q,u128* rem,u128* mask,u128* divisor,
                                      u128* temp,u128* cmp,u128* diff) {
    uint32_t bit=mask->_u32[0];
    if(!bit||(bit&(bit-1u))) return 0;
    unsigned shift=31u-(unsigned)spu_clz32(bit),steps=shift+1;
    for(unsigned i=0;i<4;i++)
        if((mask->_u32[i]!=bit&&mask->_u32[i]!=0)||(divisor->_u32[i]&(bit-1u))) return 0;
    uint32_t limit=steps==32?UINT32_MAX:((1u<<steps)-1u);
    for(unsigned i=0;i<4;i++){
        uint32_t d=divisor->_u32[i]>>shift,r=rem->_u32[i],digits=d?r/d:limit;
        if(digits>limit) digits=limit;
        uint32_t before=r-(digits&~1u)*d,bl=mask->_u32[i]!=0;
        uint32_t qb=q->_u32[i]|(bl?(digits&~1u):0),reject=d>before;
        temp->_u32[i]=qb|bl;cmp->_u32[i]=reject?UINT32_MAX:0;diff->_u32[i]=before-d;
        q->_u32[i]=reject?qb:temp->_u32[i];rem->_u32[i]=reject?before:diff->_u32[i];
    }
    *mask=spu_geom_qshr(*mask,steps);*divisor=spu_geom_qshr(*divisor,steps);
    return steps;
}
#endif
