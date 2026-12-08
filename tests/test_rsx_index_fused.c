#include "../libs/video/rsx_index_prepare.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t rng=0x146a44u;
static uint32_t rnd(void){rng=rng*1664525u+1013904223u;return rng;}
static void check(int yes){if(!yes)abort();}
int main(void)
{
    uint8_t source[4*257+1];
    uint32_t a[258],b[258];
    for(unsigned trial=0;trial<8192;++trial){
        size_t n=1+trial%257;
        unsigned width=trial&1?2:4;
        uint32_t base=rnd(),lo,hi,l,h;
        for(size_t i=0;i<n*width;++i)source[i+1]=(uint8_t)(rnd()>>16);
        rsx_index_decode_be(a,source+1,n,width,base,0);
        rsx_index_bounds(a,n,&lo,&hi,0);
        for(int simd=0;simd<=1;++simd){
            b[n]=0x12345678u;
            rsx_index_decode_bounds(b,source+1,n,width,base,simd,&l,&h);
            check(!memcmp(a,b,n*4)&&l==lo&&h==hi&&b[n]==0x12345678u);
        }
    }
    puts("fused index decode/bounds: 16384 comparisons PASS");
    return 0;
}
