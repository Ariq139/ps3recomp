/* Isolated table and shuffle composition test; SSE4.1 host required. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <smmintrin.h>
#include "../runtime/spu/spu_x86_insert_masks.h"

/* Previous helpers: base control plus preferred-byte/half/word/dword
 * overwrite. The CWD immediate path used compare/blend on SSE4.1. */
static inline __m128i previous(uint32_t address,unsigned width,int immediate)
{
    unsigned p=address&15u;
    if(width==4 && immediate){
        const __m128i m=_mm_cmpeq_epi32(_mm_setr_epi32(0,1,2,3),_mm_set1_epi32((int)(p>>2)));
        return _mm_blendv_epi8(_mm_setr_epi32(0x10111213,0x14151617,0x18191a1b,0x1c1d1e1f),_mm_set1_epi32(0x00010203),m);
    }
    union {uint8_t b[16];uint16_t h[8];uint32_t w[4];} r;
    r.w[0]=0x10111213u;r.w[1]=0x14151617u;r.w[2]=0x18191a1bu;r.w[3]=0x1c1d1e1fu;
    switch(width){
    case 1:r.b[p^3u]=3;break;
    case 2:r.h[(p>>1)^1u]=0x0203u;break;
    case 4:r.w[p>>2]=0x00010203u;break;
    default:{unsigned w=(p&8u)>>2;r.w[w]=0x00010203u;r.w[w+1]=0x04050607u;break;}
    }
    __m128i v;memcpy(&v,&r,16);return v;
}
static inline __m128i shuffle(__m128i a,__m128i b,__m128i c)
{
    const __m128i idx=_mm_xor_si128(c,_mm_set1_epi8(3));
    const __m128i fromb=_mm_slli_epi16(c,3);
    const __m128i r=_mm_blendv_epi8(_mm_shuffle_epi8(a,idx),_mm_shuffle_epi8(b,idx),fromb);
    const __m128i specials=_mm_setr_epi8(0,0,0,0,0,0,0,0,0,0,0,0,(char)255,(char)255,(char)128,(char)128);
    const __m128i nibble=_mm_and_si128(_mm_srli_epi16(c,4),_mm_set1_epi8(15));
    return _mm_or_si128(r,_mm_shuffle_epi8(specials,nibble));
}
static uint32_t rng=0x204896e7u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
int main(void)
{
    unsigned long long cases=0;
    for(unsigned t=0;t<10000;t++){
        uint32_t x[4],y[4];for(unsigned i=0;i<4;i++){x[i]=next();y[i]=next();}
        const __m128i a=_mm_loadu_si128((const __m128i*)x),b=_mm_loadu_si128((const __m128i*)y);
        for(unsigned low=0;low<16;low++){
            uint32_t base=(next()&~15u)|low;
            uint32_t operand=next();
            for(unsigned width=1;width<=8;width*=2)for(int imm=0;imm<2;imm++){
                uint32_t addr=base+(imm?(uint32_t)(int32_t)((int)(operand&127u)-64):operand);
                __m128i c=spu_insert_mask(addr,width),old=previous(addr,width,imm);
                assert(_mm_movemask_epi8(_mm_cmpeq_epi8(c,old))==0xffff);
                uint8_t got[16],want[16];memcpy(want,y,16);
                unsigned p=(addr&15u)&~(width-1u),first=width<4?4-width:0;
                for(unsigned j=0;j<width;j++)want[(p+j)^3u]=((const uint8_t*)x)[(first+j)^3u];
                _mm_storeu_si128((__m128i*)got,shuffle(a,b,c));
                assert(!memcmp(got,want,16));++cases;
            }
        }
    }
    printf("PASS: %llu insertion controls and composed SHUFB results\n",cases);
    return 0;
}
