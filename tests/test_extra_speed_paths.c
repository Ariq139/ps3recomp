#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../libs/video/rsx_texture_wide.h"
#include "../runtime/spu/spu_dma_put_runs.h"
#include "../runtime/syscalls/sys_event_ring.h"

static uint32_t seed=982173;
static uint32_t rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
#if RSX_TEXTURE_SSE2
static void scalar_color(uint8_t* d, unsigned v, unsigned fmt)
{
    if(fmt==0x83){d[0]=((v>>8)&15)*17;d[1]=((v>>4)&15)*17;d[2]=(v&15)*17;d[3]=(v>>12)*17;}
    else if(fmt==0x84){d[0]=(v>>11)*255/31;d[1]=((v>>5)&63)*255/63;d[2]=(v&31)*255/31;d[3]=255;}
    else if(fmt==0x97){d[0]=(v>>11)*255/31;d[1]=((v>>6)&31)*255/31;d[2]=((v>>1)&31)*255/31;d[3]=(v&1)?255:0;}
    else {d[0]=((v>>10)&31)*255/31;d[1]=((v>>5)&31)*255/31;d[2]=(v&31)*255/31;d[3]=(fmt==0x9D||(v&0x8000))?255:0;}
}
static void texture(void)
{
    uint8_t src[2053], dst[2053], want[2053];
    for (unsigned width=2;width<=4;width+=2) for(unsigned n=1;n<=512;++n) {
        unsigned bytes=n*width;
        for(unsigned i=0;i<bytes;++i)src[i+1]=(uint8_t)rnd();
        memset(dst,0xCD,sizeof dst);memset(want,0xCD,sizeof want);
        for(unsigned i=0;i<bytes;i+=width)for(unsigned b=0;b<width;++b)
            want[3+i+b]=src[1+i+width-1-b];
        rsx_decode_endian_row(dst+3,src+1,bytes,width);
        assert(!memcmp(dst,want,sizeof dst));
    }
    for(unsigned n=1;n<=512;++n){
        memset(dst,0xCD,sizeof dst);memset(want,0xCD,sizeof want);
        for(unsigned i=0;i<n;++i){
            uint32_t v=i==0?0:i==1?0xFFFFFF:rnd()&0xFFFFFF;
            src[1+4*i]=v>>16;src[2+4*i]=v>>8;src[3+4*i]=v;src[4+4*i]=rnd();
            float f=(float)v/16777215.0f;memcpy(want+3+4*i,&f,4);
        }
        rsx_decode_depth24_row(dst+3,src+1,n);
        assert(!memcmp(dst,want,sizeof dst));
    }
    const unsigned formats[]={0x82,0x83,0x84,0x97,0x9D};
    const unsigned positions[]={0,1,4,5,2,3,6,7};
    for(unsigned f=0;f<5;++f)for(unsigned v=0;v<65536;v+=8){
        uint8_t tile[18], got[39], expected[39];
        memset(got,0xCD,sizeof got);memset(expected,0xCD,sizeof expected);
        for(unsigned i=0;i<8;++i){
            tile[1+2*i]=(v+i)>>8;tile[2+2*i]=v+i;
            unsigned pos=positions[i];
            scalar_color(expected+(pos<4?1:21)+4*(pos&3),v+i,formats[f]);
        }
        rsx_decode_packed16_tile4x2(got+1,got+21,tile+1,formats[f]);
        assert(!memcmp(got,expected,sizeof got));
    }
}
#endif
static unsigned char bitmap[1u<<(32-SPU_COH_LINE_SHIFT-3)];
static uint32_t notified[192];static unsigned nn;
static const int self=71;
void spu_coh_notify_write_except(uint32_t line,const void* owner)
{
    assert(owner==&self && nn<192);
    notified[nn++]=line;
}
static void mark(uint32_t ea)
{
    uint32_t line=ea>>SPU_COH_LINE_SHIFT;
    spu_coh_bitmap_mark_bit(bitmap+(line>>3),(unsigned char)(1u<<(line&7u)));
}
static uint8_t src[16384],dst[16384],want[16384];
static void dma(void)
{
    g_spu_coh_bits=bitmap;
    for(unsigned trial=0;trial<4000;++trial){
        uint32_t ea=trial&1?0xffffc000u+(rnd()%128):0x10000u+(rnd()%128);
        uint32_t size=(uint32_t)(1+rnd()%sizeof src);
        if((uint64_t)ea+size>0x100000000ull)size=(uint32_t)(0x100000000ull-ea);
        uint32_t first=ea&~127u,last=(ea+size-1u)&~127u;
        unsigned n=((last-first)>>7)+1u;
        memset(bitmap+(first>>10),0,(last>>10)-(first>>10)+1u);
        unsigned before[129]={0},late[129]={0};
        for(unsigned i=0;i<n;++i){before[i]=rnd()%7==0;if(before[i])mark(first+i*128u);}
        for(unsigned i=0;i<size;++i)src[i]=(uint8_t)rnd();
        memset(dst,0xA5,sizeof dst);memset(want,0xA5,sizeof want);
        uint64_t deferred[3]={0};
        spu_put_copy_runs(dst,src,ea,size,deferred);
        for(unsigned i=0;i<size;++i)if(!before[((ea+i)-first)>>7])want[i]=src[i];
        assert(!memcmp(dst,want,sizeof dst));
        for(unsigned i=0;i<n;++i){
            assert(!!(deferred[i>>6]&(UINT64_C(1)<<(i&63)))==before[i]);
            if(!before[i]&&rnd()%5==0){late[i]=1;mark(first+i*128u);}
        }
        for(unsigned i=0;i<size;++i){unsigned line=((ea+i)-first)>>7;if(late[line])dst[i]=want[i]=0xE7;else if(before[line])want[i]=src[i];}
        nn=0;spu_put_finish_runs(dst,src,ea,size,deferred,&self);
        assert(!memcmp(dst,want,sizeof dst));
        unsigned k=0;for(unsigned i=0;i<n;++i)if(before[i]||late[i])assert(k<nn&&notified[k++]==first+i*128u);
        assert(k==nn);
    }
    g_spu_coh_bits=0;
}
static void event_ring(void)
{
    for(int cap=1;cap<=127;++cap)for(int i=0;i<cap;++i)
        assert(sys_event_ring_next(i,cap)==(i+1)%cap);
}
int main(void){
#if RSX_TEXTURE_SSE2
    texture();
#endif
    dma();event_ring();puts("extra speed paths: parity passed");return 0;
}
