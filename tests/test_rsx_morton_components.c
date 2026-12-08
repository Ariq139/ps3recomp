#include "../libs/video/rsx_texture_wide.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#if RSX_TEXTURE_SSE2
static uint32_t rng=0x99725u;
static uint32_t rnd(void){rng=rng*1664525u+1013904223u;return rng;}
int main(void)
{
    const unsigned bpp[]={1,2,2,4,4,8,16};
    const unsigned component[]={0,0,2,2,4,2,4};
    const unsigned order[]={0,1,4,5,2,3,6,7};
    uint8_t source[129],top[65],bottom[65],want[128];
    for(unsigned trial=0;trial<4096;++trial) {
        for(unsigned i=0;i<sizeof source;++i)source[i]=(uint8_t)(rnd()>>16);
        for(unsigned f=0;f<7;++f) {
            unsigned n=bpp[f],c=component[f]?component[f]:1u;
            memset(top,0xa5,sizeof top);memset(bottom,0xa5,sizeof bottom);
            for(unsigned i=0;i<8;++i)
                for(unsigned j=0;j<n;j+=c)
                    for(unsigned k=0;k<c;++k)
                        want[i*n+j+k]=source[1+order[i]*n+j+c-1-k];
            rsx_decode_component_tile4x2(top,bottom,source+1,n,component[f]);
            assert(!memcmp(top,want,4*n) && !memcmp(bottom,want+4*n,4*n));
            assert(top[4*n]==0xa5 && bottom[4*n]==0xa5);
        }
#if !defined(__FAST_MATH__) && !defined(_M_FP_FAST)
        float depth[8];
        for(unsigned i=0;i<8;++i) {
            const uint8_t* p=source+1+4*order[i];
            depth[i]=(float)(((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2])/16777215.0f;
        }
        rsx_decode_depth24_tile4x2(top,bottom,source+1);
        assert(!memcmp(top,depth,16) && !memcmp(bottom,depth+4,16));
#endif
    }
    puts("Morton component tiles: 32768 format comparisons");
    return 0;
}
#else
int main(void){puts("SKIP: requires SSE2");return 77;}
#endif
