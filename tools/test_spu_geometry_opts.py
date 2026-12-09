#!/usr/bin/env python3
"""Static transform checks and C differential tests for new geometry helpers."""
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import unittest
from spu_geometry_opts import optimize
from outline_spu_loop import outline, instrument_native
from spu_kernel_replay import extract_transformed

ROOT=Path(__file__).resolve().parents[1]
LOW=bytes.fromhex('00010203101112138080808080808080')
HIGH=bytes.fromhex('80808080808080800405060714151617')
BLOCK='''    kr10 = spu_ls_read128(ctx, 0x100);
    kr11 = spu_ls_read128(ctx, 0x110);
    kr12 = spu_shufb(kr1, kr2, kr10);
    kr13 = spu_shufb(kr3, kr4, kr11);
    kr14 = spu_or(kr12, kr13);
    kr12 = spu_il(1);
    kr13 = spu_il(2);
    kr15 = spu_ls_read128(ctx, 0x100);
    kr16 = spu_ila(0x10203);
    kr17 = spu_shufb(kr5, kr5, kr16);
    kr18 = spu_il(0);
    kr19 = spu_fma(kr5, kr6, kr18);
    kr20 = spu_rotqmby(kr5, kr6);
    kr21 = spu_rotqmby(kr5, kr6);
'''
DIV='''void kernel(spu_context* ctx) {
    ctx->gpr[100] = spu_il(0);
loc_00000100:
    ctx->gpr[7] = spu_or(ctx->gpr[1], ctx->gpr[3]);
    ctx->gpr[3] = spu_rotqmbii(ctx->gpr[3], -1);
    ctx->gpr[5] = spu_clgt(ctx->gpr[4], ctx->gpr[2]);
    /* nop */;
    ctx->gpr[6] = spu_sf(ctx->gpr[4], ctx->gpr[2]);
    ctx->gpr[4] = spu_rotqmbii(ctx->gpr[4], -1);
    ctx->gpr[1] = spu_selb(ctx->gpr[7], ctx->gpr[1], ctx->gpr[5]);
    /* nop */;
    ctx->gpr[2] = spu_selb(ctx->gpr[6], ctx->gpr[2], ctx->gpr[5]);
    if (ctx->gpr[3]._u32[0] != 0) goto loc_00000100;
    ctx->gpr[99] = spu_il(0);
}
'''
DRIVER=r'''
#include "spu_geometry_helpers.h"
#include "tests/spu_ls_watch_fixture.h"
#include <assert.h>
#include <fenv.h>
#include <stdio.h>
static uint32_t seed=0x01234567u;
static uint32_t rnd(void){seed=1664525u*seed+1013904223u;return seed;}
static u128 vec(void){u128 r;for(unsigned i=0;i<4;i++)r._u32[i]=rnd();return r;}
static void reference(u128* q,u128* r,u128* m,u128* d,u128* t,u128* c,u128* f){
 do{*t=spu_or(*q,*m);*m=spu_rotqmbii(*m,-1);*c=spu_clgt(*d,*r);
    *f=spu_sf(*d,*r);*d=spu_rotqmbii(*d,-1);*q=spu_selb(*t,*q,*c);
    *r=spu_selb(*f,*r,*c);}while(m->_u32[0]);
}
int main(void){
 for(unsigned n=0;n<100000;n++){
    u128 v[7],w[7];unsigned k=n%32;uint32_t bit=1u<<k;
    for(unsigned j=0;j<7;j++)v[j]=vec();
    for(unsigned i=0;i<4;i++){v[2]._u32[i]=(i==0||(rnd()&1))?bit:0;
      v[3]._u32[i]=(n%5==0)?0:rnd()&~(bit-1u);}
    memcpy(w,v,sizeof(v));reference(v,v+1,v+2,v+3,v+4,v+5,v+6);
    assert(spu_geom_divide(w,w+1,w+2,w+3,w+4,w+5,w+6)==k+1);
    assert(!memcmp(v,w,sizeof(v)));
    w[2]._u32[0]=3;memcpy(v,w,sizeof(v));
    assert(!spu_geom_divide(w,w+1,w+2,w+3,w+4,w+5,w+6));
    assert(!memcmp(v,w,sizeof(v)));
 }
 const int modes[]={FE_TONEAREST,FE_DOWNWARD,FE_UPWARD,FE_TOWARDZERO};
 for(unsigned mode=0;mode<4;mode++){
    assert(!fesetround(modes[mode]));
    for(unsigned n=0;n<100000;n++){
       u128 a=vec(),b=vec(),z=spu_il(0);
       u128 f=spu_fma(a,b,z),g=spu_fm(a,b);
       assert(!memcmp(&f,&g,16));
       f=spu_fms(a,b,z);assert(!memcmp(&f,&g,16));
       u128 c=vec(),d=vec();
       u128 m=spu_shufb_mask_words(0x00010203,0x10111213,0x80808080,0x80808080);
       u128 h=spu_shufb_mask_words(0x80808080,0x80808080,0x04050607,0x14151617);
       u128 live_m=m;if(n&1)live_m._u8[n%16]^=1;
       u128 x=spu_geom_pack(a,b,live_m,c,d,h,m,h,0,1);
       u128 y=spu_or(spu_shufb(a,b,live_m),spu_shufb(c,d,h));
       assert(!memcmp(&x,&y,16));
    }
 }
 puts("geometry arithmetic, pack and complete division register parity PASS");
}
'''

class GeometryTests(unittest.TestCase):
    def test_rewrites(self):
        plan=(frozenset(('masks','fusion','loads','arithmetic')),{0x100:LOW,0x110:HIGH})
        s=optimize(BLOCK,plan)
        for token in ('spu_geom_pack(', 'SPU_GEOM_WORD(', 'spu_ls_forward_allowed(ctx) ?', '/* zero addend */','/* repeated rotate */'):
            self.assertIn(token,s)
        for barrier in ('    spu_ls_write128(ctx, 0x100, kr1);\n','loc_00000020:\n'):
            self.assertNotIn('spu_ls_forward_allowed(ctx) ?',optimize(BLOCK.replace('    kr15 =',barrier+'    kr15 ='),plan))
        for change in (BLOCK.replace('    kr12 = spu_il(1);\n',''),
                       BLOCK.replace('    kr14 =','    kr1 = spu_il(9);\n    kr14 ='),
                       BLOCK.replace('    kr14 =','    kr22 = spu_ori(kr12, 0);\n    kr14 =')):
            self.assertNotIn('spu_geom_pack(',optimize(change,plan))

    def test_division_transform(self):
        plan=(frozenset(('division',)),{})
        data,info=outline(DIV.encode(),'kernel',0x100,0x100,0x128,'NATIVE',geometry=plan)
        self.assertEqual(info['geometry_sites']['division'],1)
        extract_transformed(data.decode(),info['helper'],allow_leaf=True,geometry=plan)
        self.assertIn(b'sample->iterations+=geom_div_iterations',instrument_native(data,info))
        with self.assertRaises(ValueError):
            outline(DIV.replace('spu_sf(ctx->gpr[4], ctx->gpr[2])','spu_sf(ctx->gpr[2], ctx->gpr[4])').encode(),
                    'kernel',0x100,0x100,0x128,'NATIVE',geometry=plan)

    def test_native_helpers(self):
        cc=os.environ.get('CC') or shutil.which('clang') or shutil.which('cc')
        if not cc: self.skipTest('native C compiler unavailable')
        isa=['-msse4.1'] if platform.machine().lower() in ('x86_64','amd64') else []
        with tempfile.TemporaryDirectory() as folder:
            source=Path(folder)/'driver.c';source.write_text(DRIVER)
            for flags in (isa,isa+['-DSPU_SCALAR_HELPERS=1']):
                exe=Path(folder)/('driver.exe' if os.name=='nt' else 'driver')
                command=[cc,'-std=gnu17','-O2','-UNDEBUG','-ffp-contract=off',*flags,
                         '-I'+str(ROOT),'-I'+str(ROOT/'include'),'-I'+str(ROOT/'runtime/spu'),str(source),'-o',str(exe)]
                if os.name!='nt': command+=['-lm']
                subprocess.run(command,check=True,timeout=90)
                subprocess.run([str(exe)],check=True,timeout=60)

if __name__=='__main__':
    unittest.main()
