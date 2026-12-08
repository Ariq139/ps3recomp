#include "../rsx_vp_upload.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
static rsx_dispatch a,b;
static u32 rng=12345;
static u32 rnd(void){rng=rng*1664525u+1013904223u;return rng;}
static void scalar_upload(rsx_dispatch* rsx,u32 method,u32 value){
    const u32 idx=method>>2;
    ++rsx->seen[idx];rsx->regs[idx]=value;
    (void)rsx_dispatch_vp_upload_word(rsx,method,value);
}
int main(void){
    memset(&a,0,sizeof(a));memset(&b,0,sizeof(b));
    rsx_vp_generation_init(&a.vp_generation,1);
    rsx_vp_generation_init(&b.vp_generation,1);
    for(unsigned n=0;n<10000;++n){
        const u32 base=(n&1)?0x0B80u:0x1F00u;
        u32 start=rnd()%32,count=1+rnd()%(32-start);
        u32 load=(n%11)?rnd()%560:0xFFFFFFFFu;
        u32 method=base+4*start, lm=base==0x0B80u?0x1E9Cu:0x1EFCu;
        scalar_upload(&a,lm,load);scalar_upload(&b,lm,load);
        u8 bytes[128];
        for(u32 i=0;i<count;++i){u32 w=rnd();
            bytes[4*i]=(u8)(w>>24);bytes[4*i+1]=(u8)(w>>16);
            bytes[4*i+2]=(u8)(w>>8);bytes[4*i+3]=(u8)w;
            scalar_upload(&a,method+4*i,w);}
        assert(rsx_dispatch_vp_run(&b,method,bytes,count));
        assert(!memcmp(&a,&b,sizeof(a)));
        assert(!rsx_dispatch_vp_run(&b,0x1F7Cu,bytes,2));
        assert(!rsx_dispatch_vp_run(&b,0x1808u,bytes,1));
        assert(!rsx_dispatch_vp_run(&b,0xFFFFFFFCu,bytes,1));
        assert(!memcmp(&a,&b,sizeof(a)));
    }
    /* Overlap the destination register window: the packet must be fully
     * snapshotted before the first register store overwrites its next word. */
    for(unsigned k=0;k<2;++k){
        const u32 base=k?RSX_VP_UPLOAD_CONST:RSX_VP_UPLOAD_INST;
        u8* source=(u8*)&b.regs[(base>>2)-1];
        for(unsigned i=0;i<16;++i)source[i]=(u8)rnd();
        memcpy(&a,&b,sizeof(a));
        u8 bytes[16];memcpy(bytes,source,sizeof(bytes));
        for(u32 i=0;i<4;++i){
            const u8* p=bytes+4*i;
            const u32 value=((u32)p[0]<<24)|((u32)p[1]<<16)|((u32)p[2]<<8)|p[3];
            scalar_upload(&a,base+4*i,value);
        }
        assert(rsx_dispatch_vp_run(&b,base,source,4));
        assert(!memcmp(&a,&b,sizeof(a)));
    }
    puts("PASS bulk shader dispatch");
}
