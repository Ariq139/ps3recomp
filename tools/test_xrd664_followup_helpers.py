#!/usr/bin/env python3
"""Compile the actual scaled-address and snapshot-ramp helpers in isolation."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]

def extract(source,name):
    m=re.search(r"(?m)^static (?:inline )?[^\n]*\b"+name+r"\s*\([^)]*\)\s*\{",source)
    if not m: raise ValueError(name)
    i,depth=m.end(),1
    while depth:
        depth+={"{" : 1, "}" : -1}.get(source[i],0)
        i+=1
    return source[m.start():i]

HARNESS=r'''
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define CELL_AUDIO_BLOCK_SAMPLES 256u

/* Synthetic guest memory with logged addresses and widths. Hashing addresses
 * into the same backing array intentionally exercises overlapping writes. */
typedef struct { u32 addr,width,value,write; } Access;
static Access trace[4096],expected[4096];
static u32 count;
static uint8_t mem[65536],initial[65536],wanted[65536];
static u32 rd(u32 a,u32 n){
    u32 v=0;
    for(u32 i=0;i<n;++i)v=(v<<8)|mem[(a+i)&65535u];
    assert(count<4096);trace[count++]=(Access){a,n,v,0};return v;
}
static void wr(u32 a,u32 n,u32 v){
    assert(count<4096);trace[count++]=(Access){a,n,v,1};
    for(u32 i=0;i<n;++i)mem[(a+i)&65535u]=(uint8_t)(v>>(8u*(n-i-1u)));
}
static uint8_t vm_read8(u32 a){return (uint8_t)rd(a,1);}
static uint16_t vm_read16(u32 a){return (uint16_t)rd(a,2);}
static u32 vm_read32(u32 a){return rd(a,4);}
static void vm_write8(u32 a,uint8_t v){wr(a,1,v);}
static void vm_write16(u32 a,uint16_t v){wr(a,2,v);}
static void vm_write32(u32 a,u32 v){wr(a,4,v);}
static struct {u32 ds_dx,dt_dy;} s_nv3089;
HELPERS
static void original_blit(u32 src,u32 dst,u32 in_pitch,u32 dst_pitch,
    u32 out_x,u32 out_y,u32 out_w,u32 out_h,u32 u0,u32 v0,
    u32 cx0,u32 cy0,u32 cx1,u32 cy1,u32 bpp)
{
    for(u32 y=0;y<out_h;++y) {
        u32 dy=out_y+y;
        if(dy<cy0||dy>=cy1)continue;
        u32 sy=(u32)((nv3089_origin(v0)+(u64)y*s_nv3089.dt_dy)>>20);
        for(u32 x=0;x<out_w;++x) {
            u32 dx=out_x+x;
            if(dx<cx0||dx>=cx1)continue;
            u32 sx=(u32)((nv3089_origin(u0)+(u64)x*s_nv3089.ds_dx)>>20);
            u32 s=src+sy*in_pitch+sx*bpp,d=dst+dy*dst_pitch+dx*bpp;
            if(bpp==4)vm_write32(d,vm_read32(s));
            else if(bpp==2)vm_write16(d,vm_read16(s));
            else vm_write8(d,vm_read8(s));
        }
    }
}
static u32 rng=0x573158d2u;
static u32 rnd(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void test_blit(void)
{
    unsigned tested=0;
    for(unsigned t=0;t<1024;++t){
        for(u32 i=0;i<65536u;++i)initial[i]=(uint8_t)(rnd()>>16);
        u32 src=t&1?0xfffffff0u:0x1000u,dst=src+((t%5u)*4u);
        u32 pitch=128u,bpp=1u<<(t%3u),ox=t%7u,oy=t%3u;
        u32 w=32u,h=12u,u0=rnd()&65535u,v0=rnd()&65535u;
        u32 x0=ox+t%8u,x1=ox+w-t%6u,y0=oy+t%4u,y1=oy+h-t%3u;
        s_nv3089.ds_dx=(t&1)?rnd():(rnd()&0x003fffffu);
        s_nv3089.dt_dy=(t&2)?rnd():(rnd()&0x003fffffu);
        memcpy(mem,initial,sizeof mem);count=0;
        original_blit(src,dst,pitch,pitch,ox,oy,w,h,u0,v0,x0,y0,x1,y1,bpp);
        const u32 n=count;memcpy(expected,trace,n*sizeof(*trace));memcpy(wanted,mem,sizeof mem);
        memcpy(mem,initial,sizeof mem);count=0;
        assert(nv3089_linear_scale_offsets(src,dst,pitch,pitch,ox,oy,w,h,u0,v0,x0,y0,x1,y1,bpp));
        assert(count==n && !memcmp(expected,trace,n*sizeof(*trace)));
        assert(!memcmp(wanted,mem,sizeof mem));
        ++tested;
    }
    printf("scale offsets: %u exact access-order and overlapping-memory comparisons\n",tested);
}
static void scalar_ramp(float* dst,const float* src,const float* gains,u32 nch)
{
    for(u32 i=0;i<CELL_AUDIO_BLOCK_SAMPLES;++i){
        float level=gains[i];
        float left=ld_be_f32(&src[i*nch])*level,right=ld_be_f32(&src[i*nch+1])*level;
        if(nch==8){
            float center=ld_be_f32(&src[i*8+2])*level*0.707f;
            float lfe=ld_be_f32(&src[i*8+3])*level*0.5f;
            float rl=ld_be_f32(&src[i*8+4])*level*0.5f;
            float rr=ld_be_f32(&src[i*8+5])*level*0.5f;
            float sl=ld_be_f32(&src[i*8+6])*level*0.3f;
            float sr=ld_be_f32(&src[i*8+7])*level*0.3f;
            left+=center+lfe+rl+sl;right+=center+lfe+rr+sr;
        }
        dst[i*2]+=left;dst[i*2+1]+=right;
    }
}
static void test_ramp(void)
{
    float src[256*8],gains[256],want[512],got[512];
    for(unsigned t=0;t<512;++t){
        const u32 nch=(t&1)?2u:8u;
        for(u32 i=0;i<256*nch;++i){
            u32 v=rnd();
            unsigned char* p=(unsigned char*)&src[i];
            p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
            p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
        }
        for(u32 i=0;i<256;++i)gains[i]=(float)((t&2)?255u-i:i)/255.0f;
        for(u32 i=0;i<512;++i)want[i]=got[i]=(float)((int)(i%17u)-8)/8.0f;
        scalar_ramp(want,src,gains,nch);
        audio_mix_snapshot_ramp(got,src,gains,nch);
        for(u32 i=0;i<512;++i){
            if(isnan(want[i]))assert(isnan(got[i]));
            else assert(!memcmp(&want[i],&got[i],sizeof(float)));
        }
    }
    puts("snapshot ramp: 512 stereo/surround PCM comparisons");
}
int main(void){test_blit();test_ramp();return 0;}
'''

def main():
    cc=shutil.which(os.environ.get("CC","cc")) or shutil.which("clang") or shutil.which("gcc")
    if not cc: raise SystemExit("C compiler required")
    video=(ROOT/"libs/video/cellGcmSys.c").read_text()
    audio=(ROOT/"libs/audio/cellAudio.c").read_text()
    helpers="\n".join([extract(video,n) for n in ("nv3089_origin","nv3089_linear_scale_offsets")]
                      +[extract(audio,n) for n in ("ld_be_f32","audio_mix_snapshot_ramp")])
    with tempfile.TemporaryDirectory() as tmp:
        c=Path(tmp)/"helpers.c"
        exe=Path(tmp)/("helpers.exe" if os.name=="nt" else "helpers")
        c.write_text(HARNESS.replace("HELPERS",helpers))
        subprocess.run([cc,"-std=c11","-O2","-UNDEBUG","-ffp-contract=off",
                        str(c),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True,timeout=30,
                       env=dict(os.environ,GCM_NV3089_SCALE_OFFSETS="1"))

if __name__=="__main__":main()
