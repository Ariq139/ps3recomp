/* Differential against previous scalar lane/half implementations and
 * independent bit-index reference. Run only on a suitable x86 host. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_x86_integer_lanes.h"
static uint32_t rng=0x6e7de3e6u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static inline __m128i old_quad(__m128i a,uint32_t count,unsigned op)
{
    unsigned n=count&7u;if(!n)return a;
    uint32_t w[4];memcpy(w,&a,16);
    uint64_t hi=((uint64_t)w[0]<<32)|w[1],lo=((uint64_t)w[2]<<32)|w[3];
    uint64_t h,l;
    if(op==2){h=hi>>n;l=(lo>>n)|(hi<<(64-n));}
    else{h=(hi<<n)|(lo>>(64-n));l=(lo<<n)|(op==1?hi>>(64-n):0);}
    w[0]=(uint32_t)(h>>32);w[1]=(uint32_t)h;w[2]=(uint32_t)(l>>32);w[3]=(uint32_t)l;
    memcpy(&a,w,16);return a;
}
static inline __m128i old_clz(__m128i a)
{
    uint32_t w[4];memcpy(w,&a,16);
    for(unsigned i=0;i<4;i++)w[i]=w[i]?(uint32_t)__builtin_clz(w[i]):32u;
    memcpy(&a,w,16);return a;
}
static inline __m128i new_quad(__m128i a,uint32_t count,unsigned op)
{
    return op==0?spu_x86_quad_left(a,count):op==1?spu_x86_quad_rotate(a,count):spu_x86_quad_right(a,count);
}
static unsigned long long quads,counts;
static void check_quad(const uint32_t w[4],uint32_t count,unsigned op)
{
    __m128i a,g,o;memcpy(&a,w,16);g=new_quad(a,count,op);o=old_quad(a,count,op);
    uint32_t got[4],old[4],want[4]={0};memcpy(got,&g,16);memcpy(old,&o,16);
    for(int dst=0;dst<128;dst++){
        int src=dst+(op==2?-(int)(count&7u):(int)(count&7u));
        if(op==1)src&=127;
        if(src>=0&&src<128&&((w[src/32]>>(31-src%32))&1u))want[dst/32]|=UINT32_C(1)<<(31-dst%32);
    }
    assert(!memcmp(got,want,16)&&!memcmp(old,want,16));++quads;
}
static void check_clz(const uint32_t w[4])
{
    __m128i a,g,o;memcpy(&a,w,16);g=spu_x86_clz(a);o=old_clz(a);
    uint32_t got[4],old[4];memcpy(got,&g,16);memcpy(old,&o,16);
    for(unsigned i=0;i<4;i++){
        unsigned want=0;for(uint32_t mask=UINT32_C(1)<<31;mask&&!(w[i]&mask);mask>>=1)++want;
        assert(got[i]==want&&old[i]==want);++counts;
    }
}
int main(void)
{
    for(unsigned i=0;i<128;i++){
        uint32_t w[4]={0};w[i/32]=UINT32_C(1)<<(31-i%32);
        for(unsigned n=0;n<8;n++)for(unsigned op=0;op<3;op++)check_quad(w,n,op);
    }
    for(unsigned i=0;i<20000;i++){
        uint32_t w[4];for(unsigned j=0;j<4;j++)w[j]=next();
        for(unsigned n=0;n<8;n++)for(unsigned op=0;op<3;op++)check_quad(w,(next()&~7u)|n,op);
    }
    unsigned csr=_mm_getcsr();const unsigned modes[]={_MM_ROUND_NEAREST,_MM_ROUND_DOWN,_MM_ROUND_UP,_MM_ROUND_TOWARD_ZERO};
    for(unsigned r=0;r<4;r++)for(unsigned f=0;f<2;f++){
        _mm_setcsr((csr&~(_MM_ROUND_MASK|0x8040u))|modes[r]|(f?0x8040u:0));
        for(unsigned k=0;k<32;k++){
            uint32_t p=UINT32_C(1)<<k,w[4]={p-1,p,p+1,UINT32_MAX};check_clz(w);
        }
        for(unsigned j=0;j<100000;j++){
            uint32_t w[4];for(unsigned k=0;k<4;k++)w[k]=next()>>(next()&31u);check_clz(w);
        }
    }
    _mm_setcsr(csr);
    printf("PASS: %llu quadword vectors; %llu CLZ lanes (all MXCSR rounding modes, FTZ/DAZ on/off)\n",quads,counts);return 0;
}
