/* Independent scalar oracle for modular VMX multiply-accumulate. */
#define PPU_VMX_ENABLE_SSE2 1
#include "../runtime/ppu/ppu_vmx.h"
#include <assert.h>
#include <stdio.h>

typedef void (*op_fn)(void*,const void*,const void*,const void*);
static uint32_t seed = 0x325fab13u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint32_t read_be(const uint8_t* p, unsigned n) {
    uint32_t v = 0; for (unsigned i=0;i<n;i++) v = (v<<8)|p[i]; return v;
}
static void write_be(uint8_t* p,unsigned n,uint32_t v) {
    while(n) { p[--n]=(uint8_t)v; v>>=8; }
}
static void oracle(int op,uint8_t* d,const uint8_t* a,const uint8_t* b,const uint8_t* c) {
    unsigned width=op==0?2:4, elem=op==1||op==2?1:2;
    for (unsigned i=0;i<16;i+=width) {
        uint64_t sum=read_be(c+i,width);
        for(unsigned j=0;j<width;j+=elem) {
            int64_t x=read_be(a+i+j,elem), y=read_be(b+i+j,elem);
            if(op==2 && x>=128) x-=256;
            if(op==4) { if(x>=32768)x-=65536; if(y>=32768)y-=65536; }
            sum+=(uint64_t)(x*y);
        }
        write_be(d+i,width,(uint32_t)sum);
    }
}
int main(void) {
    const op_fn f[]={vmx_vmladduhm,vmx_vmsumubm,vmx_vmsummbm,vmx_vmsumuhm,vmx_vmsumshm};
    for(int k=0;k<20000;k++) {
        uint8_t a[16],b[16],c[16],want[16],out[17],alias[16];
        for(int i=0;i<16;i++) { a[i]=(uint8_t)rnd(); b[i]=(uint8_t)rnd(); c[i]=(uint8_t)rnd(); }
        if(k==0) { memset(a,255,16); memset(b,255,16); memset(c,255,16); }
        if(k==1) for(int i=0;i<16;i++) a[i]=b[i]=(i&1)?0:128;
        for(int op=0;op<5;op++) {
            oracle(op,want,a,b,c);
            f[op](out+1,a,b,c); assert(!memcmp(out+1,want,16));
            memcpy(alias,a,16); f[op](alias,alias,b,c); assert(!memcmp(alias,want,16));
            memcpy(alias,b,16); f[op](alias,a,alias,c); assert(!memcmp(alias,want,16));
            memcpy(alias,c,16); f[op](alias,a,b,alias); assert(!memcmp(alias,want,16));
        }
    }
    puts("VMX modular multiply-accumulate differential passed");
    return 0;
}
