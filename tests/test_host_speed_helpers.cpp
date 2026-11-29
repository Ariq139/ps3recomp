#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "../runtime/ppu/ppu_lookup_cache.h"
#include "../runtime/ppu/ppu_bulk_reservation.h"
#include "../libs/video/rsx_texture_speed.h"
#if defined(__SSE2__) || defined(_M_X64)
#include "../libs/audio/audio_simd_pcm.h"
#endif
static uint32_t seed=8291;
static uint32_t rnd(){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static void lookup()
{
    PpuLookupCache<uint32_t,128> c{};
    uintptr_t a=4,b=8;
    while(c.bucket(a)!=c.bucket(b)) b+=4;
    uint32_t out=0;
    c.put(a,1,0);c.put(b,1,42);
    assert(c.get(a,1,out)&&out==0);assert(c.get(b,1,out)&&out==42);
    assert(!c.get(a,2,out));c.put(a,2,99);assert(c.get(a,2,out)&&out==99);
    for(unsigned i=0;i<10000;++i) {
        uintptr_t k=(uintptr_t)rnd()*4u;
        uint32_t gen=rnd()%17,v=rnd();
        c.put(k,gen,v);assert(c.get(k,gen,out)&&out==v);
        assert(!c.get(k,gen+18,out));
    }
}
static void texture()
{
    unsigned char b[521];
    for(unsigned i=0;i<sizeof b;++i)b[i]=(unsigned char)rnd();
    for(size_t n=1;n<=512;++n) {
        uint64_t h=rsx_texture_hash_parallel(b+1,n);
        assert(h==rsx_texture_hash_parallel(b+1,n));
        for(size_t j=0;j<n;++j) {
            b[j+1]^=1;assert(h!=rsx_texture_hash_parallel(b+1,n));b[j+1]^=1;
            b[j+1]^=128;assert(h!=rsx_texture_hash_parallel(b+1,n));b[j+1]^=128;
        }
    }
    /* Two high-bit mutations in separate words must not cancel trivially. */
    uint64_t h=rsx_texture_hash_parallel(b,128);
    b[7]^=128;b[39]^=128;
    assert(h!=rsx_texture_hash_parallel(b,128));
    b[7]^=128;b[39]^=128;
    rsx_texture_lru l{};
    uint64_t age[RSX_TEXTURE_LRU_SLOTS]={};
    uint64_t t=0;
    for(unsigned n=1;n<=RSX_TEXTURE_LRU_SLOTS;++n) {
        rsx_texture_lru_touch(&l,n-1);age[n-1]=++t;
    }
    for(unsigned k=0;k<20000;++k) {
        unsigned j=rnd()%RSX_TEXTURE_LRU_SLOTS;
        rsx_texture_lru_touch(&l,j);age[j]=++t;
        unsigned oldest=0;
        for(unsigned i=1;i<RSX_TEXTURE_LRU_SLOTS;++i)if(age[i]<age[oldest])oldest=i;
        assert(l.first==oldest+1 && l.last==j+1);
    }
}
#if defined(__SSE2__) || defined(_M_X64)
static void be(float* p,uint32_t w) {
    unsigned char* b=(unsigned char*)p;
    b[0]=w>>24;b[1]=w>>16;b[2]=w>>8;b[3]=w;
}
static float read(const float* p) {
    const unsigned char* b=(const unsigned char*)p;
    uint32_t w=(uint32_t)b[0]<<24|(uint32_t)b[1]<<16|(uint32_t)b[2]<<8|b[3];
    float f;memcpy(&f,&w,4);return f;
}
static void eq(float a,float b){assert((std::isnan(a)&&std::isnan(b))||!memcmp(&a,&b,4));}
static void audio()
{
    const float gains[]={0,-0.0f,0.25f,1,2,-1,NAN,INFINITY};
    const uint32_t words[]={0,0x80000000u,0x3f800000u,0xbf000000u,1,0x7fc00042u,0x7f800000u,0xff800000u,0x7f7fffffu};
    float src[8*33],dst[2*33],want[2*33];
    for(float gain:gains)for(unsigned n=1;n<=33;++n) {
        for(unsigned i=0;i<n*8;++i)be(src+i,words[rnd()%9]);
        for(unsigned i=0;i<n*2;++i)dst[i]=want[i]=(float)((int)(rnd()%11)-5)/8;
        float level=gain;
        if(!std::isfinite(level)||level<0)level=0;
        if(level>1)level=1;
        for(unsigned i=0;i<n;++i) {
            const float* p=src+i*8;
            float left=read(p)*level,right=read(p+1)*level;
            float c=read(p+2)*level*0.707f,l=read(p+3)*level*0.5f;
            float rl=read(p+4)*level*0.5f,rr=read(p+5)*level*0.5f;
            float sl=read(p+6)*level*0.3f,sr=read(p+7)*level*0.3f;
            want[i*2]+=left+(c+l+rl+sl);want[i*2+1]+=right+(c+l+rr+sr);
        }
        audio_mix_surround_constant(dst,src,n,gain);
        for(unsigned i=0;i<n*2;++i)eq(dst[i],want[i]);
    }
    for(unsigned i=0;i<10000;++i) {
        float p[4],q[4],out[4];float gain=(float)((int)(rnd()%33)-16);
        for(unsigned j=0;j<4;++j){be(p+j,words[rnd()%9]);be(q+j,words[rnd()%9]);}
        audio_pcm_add4(out,p,q,gain);
        for(unsigned j=0;j<4;++j)eq(out[j],read(q+j)+read(p+j)*gain);
    }
    assert(audio_pcm_disjoint(0x100,0x200,256));
    assert(!audio_pcm_disjoint(0x100,0x1fc,256));
    assert(!audio_pcm_disjoint(0xfffffffc,0x100,8));
    assert(!audio_pcm_disjoint(0x101,0x200,4));
}
#endif
static unsigned char reservation_bits[1u << (32-SPU_COH_LINE_SHIFT-3)];
static uint32_t notified[8];
static unsigned n_notified;
extern "C" void spu_coh_notify_write(uint32_t ea)
{
    assert(n_notified < 8);
    notified[n_notified++]=ea;
}
static void mark(uint32_t ea)
{
    uint32_t line=ea>>SPU_COH_LINE_SHIFT;
    spu_coh_bitmap_mark_bit(&reservation_bits[line>>3],(unsigned char)(1u<<(line&7u)));
}
static void bulk()
{
    assert(!vm_block_reserved(0,4096));
    g_spu_coh_bits=reservation_bits;
    mark(0);mark(128);mark(0x1000);mark(0x1800);mark(0xffffff80u);
    assert(!vm_block_reserved(0x100,32));
    assert(vm_block_reserved(0x0fff,2));
    assert(!vm_block_reserved(0x1000,0));
    vm_block_notify(0x1000,0);
    assert(n_notified==0);
    assert(vm_block_reserved(0x1000,2049));
    vm_block_notify(0x1000,2049);
    assert(n_notified==2 && notified[0]==0x1000 && notified[1]==0x1800);
    n_notified=0;
    assert(vm_block_reserved(0xffffff81u,256));
    vm_block_notify(0xffffff81u,256);
    assert(n_notified==3 && notified[0]==0xffffff80u && notified[1]==0 && notified[2]==128);
    g_spu_coh_bits=nullptr;
}
int main(){lookup();texture();bulk();
#if defined(__SSE2__) || defined(_M_X64)
audio();
#endif
puts("host speed helper checks passed");}
