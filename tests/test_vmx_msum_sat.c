/* Independent wide integer oracle, including the PMADDWD exceptional pair. */
#define PPU_VMX_ENABLE_SSE2 1
#include "../runtime/ppu/ppu_vmx.h"
#include <assert.h>
#include <stdio.h>
typedef void (*Op)(void*,const void*,const void*,const void*,uint32_t*);
static uint32_t seed=0xa2f84b39u;
static uint32_t rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static uint32_t read_be(const uint8_t* p,unsigned n) {
    uint32_t x=0;while(n--)x=(x<<8)|*p++;return x;
}
static void write_be(uint8_t* p,unsigned n,uint32_t x) {
    while(n){p[--n]=(uint8_t)x;x>>=8;}
}
static int64_t signed_bits(uint32_t x,unsigned bits) {
    uint64_t sign=1ull<<(bits-1);
    return (x&sign)?(int64_t)x-(int64_t)(sign*2):(int64_t)x;
}
static int64_t floor_shift15(int64_t x) {
    return x>=0?x/32768:-((-x+32767)/32768);
}
static void oracle(unsigned op,uint8_t* out,const uint8_t* a,const uint8_t* b,
                   const uint8_t* c,uint32_t* vscr) {
    const unsigned n=op<2?2:4;
    const int64_t low=op<2?-32768:op==2?0:INT32_MIN;
    const int64_t high=op<2?32767:op==2?UINT32_MAX:INT32_MAX;
    for(unsigned i=0;i<16;i+=n) {
        int64_t x;
        if(op<2) {
            x=floor_shift15(signed_bits(read_be(a+i,2),16)*signed_bits(read_be(b+i,2),16)+(op?0x4000:0));
            x+=signed_bits(read_be(c+i,2),16);
        } else if(op==2) {
            x=read_be(c+i,4);
            for(unsigned j=0;j<4;j+=2)x+=(int64_t)read_be(a+i+j,2)*read_be(b+i+j,2);
        } else {
            x=signed_bits(read_be(c+i,4),32);
            for(unsigned j=0;j<4;j+=2)x+=signed_bits(read_be(a+i+j,2),16)*signed_bits(read_be(b+i+j,2),16);
        }
        if(x<low){x=low;*vscr|=VMX_SAT;}
        if(x>high){x=high;*vscr|=VMX_SAT;}
        write_be(out+i,n,(uint32_t)x);
    }
}
int main(void) {
    Op ops[]={vmx_vmhaddshs,vmx_vmhraddshs,vmx_vmsumuhs,vmx_vmsumshs};
    for(unsigned k=0;k<50000;k++) {
        uint8_t a[16],b[16],c[16],want[16],got[17],alias[16];
        for(unsigned i=0;i<16;i++){a[i]=(uint8_t)rnd();b[i]=(uint8_t)rnd();c[i]=(uint8_t)rnd();}
        if(k<4) {
            for(unsigned i=0;i<16;i++)a[i]=b[i]=(i&1)?0:128;
            memset(c,k==0?0:k==1?255:k==2?127:128,16);
        } else if(k==4) memset(a,255,16),memset(b,255,16),memset(c,255,16);
        for(unsigned op=0;op<4;op++) {
            const uint32_t initial=(k&1)?(VMX_SAT|0x10000u):0x10000u;
            uint32_t expected=initial,actual=initial;
            oracle(op,want,a,b,c,&expected);
            ops[op](got+1,a,b,c,&actual);
            assert(actual==expected && !memcmp(got+1,want,16));
            memcpy(alias,a,16);actual=initial;ops[op](alias,alias,b,c,&actual);
            assert(actual==expected && !memcmp(alias,want,16));
            memcpy(alias,b,16);actual=initial;ops[op](alias,a,alias,c,&actual);
            assert(actual==expected && !memcmp(alias,want,16));
            memcpy(alias,c,16);actual=initial;ops[op](alias,a,b,alias,&actual);
            assert(actual==expected && !memcmp(alias,want,16));
        }
    }
    puts("VMX saturating multiply-accumulate differential passed");
    return 0;
}
