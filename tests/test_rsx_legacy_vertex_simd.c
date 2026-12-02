#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../libs/video/rsx_legacy_vertex_simd.h"

static uint32_t rng=0x13579bdfu;
static uint32_t next(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
static float bits(uint32_t n) { float f; memcpy(&f,&n,4); return f; }
static float half(uint16_t h)
{
    uint32_t s=(uint32_t)(h>>15)<<31, e=(h>>10)&31u,m=h&1023u;
    if(!e) {
        if(!m) return bits(s);
        int exp=-14; while(!(m&1024u)){ m<<=1; --exp; }
        return bits(s|((uint32_t)(exp+127)<<23)|((m&1023u)<<13));
    }
    return bits(s|(e==31?0x7f800000u:(e+112u)<<23)|(m<<13));
}
static void scalar(unsigned t,unsigned n,const uint8_t* p,float v[4])
{
    v[0]=v[1]=v[2]=0; v[3]=1;
    for(unsigned i=0;i<n;++i) {
        if(t==2) v[i]=bits((uint32_t)p[i*4]<<24|(uint32_t)p[i*4+1]<<16|(uint32_t)p[i*4+2]<<8|p[i*4+3]);
        else if(t==4) v[i]=p[i]/255.0f;
        else if(t==7) v[i]=(float)p[i];
        else {
            uint16_t w=(uint16_t)((p[2*i]<<8)|p[2*i+1]);
            if(t==1) v[i]=((float)(int16_t)w+0.5f)/32767.5f;
            else if(t==3) v[i]=half(w);
            else v[i]=(float)(int16_t)w;
        }
    }
}
int main(void)
{
    unsigned hits=0, misses=0;
    for(unsigned i=0;i<65536u;++i) {
        for(unsigned t=1;t<=7;++t) {
            if(t==6) continue;
            unsigned n=1+next()%4u, width=t==2?4u:(t==4||t==7)?1u:2u;
            uint8_t* p=malloc(n*width); assert(p);
            for(unsigned j=0;j<n*width;++j) p[j]=(uint8_t)next();
            if(t==3) { p[0]=(uint8_t)(i>>8); p[1]=(uint8_t)i; }
            float a[4],b[4]; scalar(t,n,p,a);
            if(rsx_legacy_decode_simd(t,n,p,b)) { assert(!memcmp(a,b,16)); ++hits; }
            else { ++misses;
#ifdef RSX_LEGACY_VERTEX_SIMD
                assert(t==3);
                int sub=0; for(unsigned j=0;j<n;++j) { uint16_t w=(uint16_t)((p[2*j]<<8)|p[2*j+1]); if(!(w&0x7c00u)&&(w&0x3ffu)) sub=1; }
                assert(sub);
#endif
            }
            free(p);
        }
    }
#ifdef RSX_LEGACY_VERTEX_SIMD
    assert(hits && misses);
#else
    assert(!hits);
#endif
    printf("legacy vertex SIMD: %u exact matches, %u scalar fallbacks PASS\n",hits,misses);
    return 0;
}
