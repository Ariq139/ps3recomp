#include <assert.h>
#include <stdio.h>
#if !defined(_M_ARM64EC) && (defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP>=2))
#include "../libs/audio/audio_simd_pcm.h"
static uint32_t state=0x3845de29u;
static uint32_t rnd(void) {state^=state<<13;state^=state>>17;state^=state<<5;return state;}
static void put(unsigned char* p,uint32_t v)
{ p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v; }
static float get(const unsigned char* p)
{ uint32_t v=((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];float f;memcpy(&f,&v,4);return f; }
static void equal(float a,float b)
{ if(isnan(a))assert(isnan(b));else assert(!memcmp(&a,&b,4)); }
static float scalar(const unsigned char* a,const unsigned char* b,float gain)
{ volatile float product=get(a)*gain;return get(b)+product; }
int main(void)
{
    const uint32_t edge[]={0,0x80000000u,0x3f800000u,0xbf800000u,0x00800000u,
        1,0x7f7fffffu,0xff7fffffu,0x7fc00042u,0x7f800000u,0xff800000u};
    const float gains[]={0.f,-0.f,0.125f,1.f,-1.f,16.f,-16.f};
    for(unsigned trial=0;trial<100000;++trial) {
        unsigned char src[25],dst[65];
        float out[6];
        for(unsigned i=0;i<6;++i)put(src+1+i*4,trial<121?edge[(trial+i)%11]:rnd());
        for(unsigned i=0;i<16;++i)put(dst+1+i*4,trial<121?edge[(trial/11+i)%11]:rnd());
        float gain=gains[trial%7];
        audio_pcm_add4(out,src+1,dst+1,gain);
        for(unsigned i=0;i<4;++i)equal(scalar(src+1+i*4,dst+1+i*4,gain),out[i]);
        audio_pcm_add2x8(out,src+1,dst+1,gain);
        for(unsigned i=0;i<4;++i)equal(scalar(src+1+i*4,dst+1+(i/2*8+i%2)*4,gain),out[i]);
        static const unsigned perm[]={0,2,1,5,3,4};
        audio_pcm_add6x8(out,src+1,dst+1,gain);
        for(unsigned i=0;i<6;++i)equal(scalar(src+1+perm[i]*4,dst+1+i*4,gain),out[i]);
    }
    assert(audio_pcm_disjoint_ranges(0x1000,2048,0x1800,8192));
    assert(!audio_pcm_disjoint_ranges(0x1000,2048,0x17fc,8192));
    assert(!audio_pcm_disjoint_ranges(0x1000,2048,0xfffff000u,8192));
    assert(!audio_pcm_disjoint_ranges(0x1001,2048,0x2000,8192));
    puts("PASS: stereo and six-channel PCM SIMD vs scalar");
    return 0;
}
#else
int main(void) {puts("SKIP: SSE2 unavailable");return 0;}
#endif
