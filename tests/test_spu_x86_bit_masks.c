#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_x86_bit_masks.h"
typedef union {uint32_t w[4];uint16_t h[8];uint8_t b[16];__m128i v;} vec;
/* Copies of existing scalar mask helpers. */
static inline __m128i old_fsm(__m128i a){vec x,r;x.v=a;for(int i=0;i<4;i++)r.w[i]=0u-((x.w[0]>>(3-i))&1u);return r.v;}
static inline __m128i old_fsmh(__m128i a){vec x,r;x.v=a;for(int i=0;i<8;i++)r.h[i^1]=(uint16_t)(0u-((x.w[0]>>(7-i))&1u));return r.v;}
static inline __m128i old_fsmb(__m128i a){vec x,r;x.v=a;for(int i=0;i<16;i++)r.b[i^3]=(uint8_t)(0u-((x.w[0]>>(15-i))&1u));return r.v;}
static inline __m128i old_gb(__m128i a){vec x,r={0};x.v=a;r.w[0]=((x.w[0]&1)<<3)|((x.w[1]&1)<<2)|((x.w[2]&1)<<1)|(x.w[3]&1);return r.v;}
static inline __m128i old_gbh(__m128i a){vec x,r={0};x.v=a;for(int i=0;i<8;i++)r.w[0]|=(uint32_t)(x.h[i^1]&1)<<(7-i);return r.v;}
static inline __m128i old_gbb(__m128i a){vec x,r={0};x.v=a;for(int i=0;i<16;i++)r.w[0]|=(uint32_t)(x.b[i^3]&1)<<(15-i);return r.v;}
static uint32_t rng=0x934ae2b1u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void equal(__m128i a,__m128i b){assert(_mm_movemask_epi8(_mm_cmpeq_epi8(a,b))==0xffff);}
static unsigned long long mask_checks;
static void check(__m128i a){
    equal(spu_x86_fsm(a),old_fsm(a));equal(spu_x86_fsmh(a),old_fsmh(a));equal(spu_x86_fsmb(a),old_fsmb(a));
    equal(spu_x86_gb(a),old_gb(a));equal(spu_x86_gbh(a),old_gbh(a));equal(spu_x86_gbb(a),old_gbb(a));
    vec x;x.v=a;
    equal(spu_x86_gb(spu_x86_fsm(a)),_mm_cvtsi32_si128((int)(x.w[0]&15u)));
    equal(spu_x86_gbh(spu_x86_fsmh(a)),_mm_cvtsi32_si128((int)(x.w[0]&255u)));
    equal(spu_x86_gbb(spu_x86_fsmb(a)),_mm_cvtsi32_si128((int)(x.w[0]&65535u)));mask_checks+=9;
}
int main(void){
    for(unsigned m=0;m<65536;m++){vec a;for(unsigned i=0;i<4;i++)a.w[i]=next();a.w[0]=(a.w[0]&0xffff0000u)|m;check(a.v);check(spu_x86_fsmb(a.v));}
    for(unsigned i=0;i<100000;i++){vec a;for(unsigned j=0;j<4;j++)a.w[j]=next();check(a.v);}
    printf("PASS: %llu mask/gather vector checks\n",mask_checks);return 0;
}
