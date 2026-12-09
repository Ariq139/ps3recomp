#!/usr/bin/env python3
"""Differential test for guarded invariant word-interleave loop specialization."""
import argparse
import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import tempfile

from outline_spu_loop import outline, instrument_native
from spu_kernel_replay import (SNAPSHOT_BYTES, INTERLEAVE_LO, INTERLEAVE_HI,
                               capture_interleave_matches, extract_transformed)

ROOT = Path(__file__).resolve().parents[1]
SOURCE = '''#include "image_header.h"
void kernel(spu_context* ctx) {
    goto loc_00000104;
loc_00000100:
    ctx->gpr[3] = spu_ai(ctx->gpr[3], 1);
loc_00000104:
    ctx->gpr[5] = spu_shufb(ctx->gpr[3], ctx->gpr[6], ctx->gpr[103]);
    ctx->gpr[7] = spu_shufb(ctx->gpr[6], ctx->gpr[3], ctx->gpr[104]);
    spu_ls_write128(ctx, 32, ctx->gpr[5]);
    spu_ls_write128(ctx, 48, ctx->gpr[7]);
    if (ctx->gpr[3]._u32[0] < 3) goto loc_00000100;
    ctx->pc = 0x118; g_spu_trampoline_fn = after; return;
}
'''
DRIVER = r'''
#include "spu_helpers.h"
#include "tests/spu_ls_watch_fixture.h"
#include <assert.h>
#include <string.h>
#include <stdlib.h>
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
void after(spu_context* ctx) {(void)ctx;}
double spu_job_profile_now(void) { return 1.0; }
#define kernel original
#include "original.c"
#undef kernel
#include "outlined.c"

static u128 lo_mask(void) {
    return spu_shufb_mask_words(0x00010203u,0x10111213u,0x04050607u,0x14151617u);
}
static u128 hi_mask(void) {
    return spu_shufb_mask_words(0x08090A0Bu,0x18191A1Bu,0x0C0D0E0Fu,0x1C1D1E1Fu);
}
static void masks(void) {
    u128 lo=lo_mask(),hi=hi_mask();
    assert(spu_shufb_interleave_match(lo,hi));
    for (int i=0;i<128;i++) {
        u128 altered=lo; altered._u8[i/8]^=(uint8_t)(1u<<(i%8));
        assert(!spu_shufb_interleave_match(altered,hi));
        altered=hi; altered._u8[i/8]^=(uint8_t)(1u<<(i%8));
        assert(!spu_shufb_interleave_match(lo,altered));
    }
    uint32_t seed=0x12345678;
    for (unsigned i=0;i<100000;i++) {
        u128 a,b,x,y;
        for (unsigned j=0;j<4;j++) {
            seed=seed*1664525u+1013904223u; a._u32[j]=seed;
            seed=seed*1664525u+1013904223u; b._u32[j]=seed;
        }
        if (i&1) b=a;
        x=spu_shufb_unpacklo32(a,b); y=spu_shufb_ref(a,b,lo);
        assert(!memcmp(&x,&y,16));
        x=spu_shufb_unpackhi32(a,b); y=spu_shufb_ref(a,b,hi);
        assert(!memcmp(&x,&y,16));
    }
}
int main(int argc,char** argv) {
    assert(argc==2);
    masks();
    int mode=atoi(argv[1]);
    static spu_context a,b;
    spu_context_init(&a,0); spu_context_init(&b,0);
    a.pc=b.pc=0x40;
    a.spurs_job_services=b.spurs_job_services=1;
    a.gpr[3]=b.gpr[3]=spu_il(1);
    a.gpr[6]=b.gpr[6]=spu_shufb_mask_words(0x12,0x3456,0x789a,0xbcde);
    a.gpr[103]=b.gpr[103]=lo_mask();
    a.gpr[104]=b.gpr[104]=hi_mask();
    if (mode==1) a.gpr[103]._u8[0]=b.gpr[103]._u8[0]=0x80;
    if (mode==2) a.gpr[104]._u8[15]=b.gpr[104]._u8[15]=0xff;
    g_spu_ls_rdiag=g_spu_ls_wdiag=g_spu_ls_probe=g_spu_smc_watch=g_spu_wws_probe=0;
    if (mode==3) a.int_enable=b.int_enable=1;
    if (mode==4) a.spurs_job_services=b.spurs_job_services=0;
    if (mode==5) g_spu_ls_rdiag=1;
    original(&a); kernel(&b);
    assert(!memcmp(a.gpr,b.gpr,sizeof(a.gpr)));
    assert(!memcmp(a.ls,b.ls,SPU_LS_SIZE));
    assert(a.pc==b.pc && a.status==b.status && a.stop_code==b.stop_code);
    assert(g_spu_trampoline_fn==after);
    assert(a.gpr[3]._u32[0]==3);
    return 0;
}
'''


def generate(source=SOURCE):
    return outline(source.encode(), 'kernel', 0x100, 0x104, 0x118, 'NATIVE',
                   interleave_shufb=(103,104))


def main():
    p=argparse.ArgumentParser(__doc__)
    p.add_argument('--compiler')
    p.add_argument('--avx2',action='store_true')
    args=p.parse_args()
    cc=args.compiler or os.environ.get('CC') or shutil.which('clang') or shutil.which('cc')
    if not cc: p.error('pass --compiler')
    data,info=generate()
    assert info['interleave_sites']=={'lo':1,'hi':1}
    extract_transformed(data.decode(),info['helper'],allow_leaf=True,interleave_shufb=(103,104))
    for bad in (SOURCE.replace('ctx->gpr[5] = spu_shufb', 'ctx->gpr[103] = spu_shufb'),
                SOURCE.replace('spu_ls_write128(ctx, 32, ctx->gpr[5]);',
                               'ctx->gpr[104]._u32[2] = 0;')):
        try:
            generate(bad)
        except ValueError as e:
            assert 'modified' in str(e), str(e)
        else:
            raise AssertionError('mutable mask accepted')
    try:
        extract_transformed(data.decode().replace('spu_shufb_unpacklo32','spu_shufb_unpackhi32',1),
                            info['helper'],allow_leaf=True,interleave_shufb=(103,104))
    except ValueError:
        pass
    else:
        raise AssertionError('tampered clone accepted')
    capture=bytearray(40+2*SNAPSHOT_BYTES)
    for reg,mask in ((103,INTERLEAVE_LO),(104,INTERLEAVE_HI)):
        struct.pack_into('<4I',capture,40+13*4+16*reg,*mask)
    assert capture_interleave_matches(capture,(103,104))
    capture[40+13*4+16*104]^=1
    assert not capture_interleave_matches(capture,(103,104))

    actual=ROOT/'p5_feb16/spu/spu_job_A96F7BFCEB376D57/spu_recomp.c'
    if actual.exists():
        raw=actual.read_bytes()
        fn='p5_job_A96F7BFC_spu_func_00000040'
        for start,entry,end in ((0x654,0x658,0x1324),(0x2dfc,0x2e00,0x3ad0)):
            candidate,meta=outline(raw,fn,start,entry,end,'NATIVE',interleave_shufb=(103,104))
            assert meta['interleave_sites']=={'lo':68,'hi':64},meta
            extract_transformed(candidate.decode().replace('\r\n','\n'),meta['helper'],
                                allow_leaf=True,interleave_shufb=(103,104))
            raw=candidate
        print('A96: 132 eligible sites in each of two chained outlines')

    x86=platform.machine().lower() in ('x86_64','amd64','x64')
    if args.avx2 and not x86: p.error('--avx2 requires x86')
    isa=['-mavx2'] if args.avx2 else ['-msse4.1'] if x86 else []
    with tempfile.TemporaryDirectory(prefix='spu-interleave-') as tmp:
        d=Path(tmp)
        (d/'image_header.h').write_text('#pragma once\n#include "spu_helpers.h"\nvoid after(spu_context*);\n')
        (d/'original.c').write_text(SOURCE)
        (d/'driver.c').write_text(DRIVER)
        for profile in (False,True):
            (d/'outlined.c').write_bytes(instrument_native(data,info) if profile else data)
            for flags in (isa,isa+['-DSPU_SCALAR_HELPERS=1']):
                exe=d/('run.exe' if os.name=='nt' else 'run')
                command=[cc,'-std=gnu17','-O2','-UNDEBUG','-ffp-contract=off',*flags,
                         '-I'+str(d),'-I'+str(ROOT),'-I'+str(ROOT/'include'),
                         '-I'+str(ROOT/'runtime/spu'),'-I'+str(ROOT/'runtime/platform'),
                         str(d/'driver.c'),'-o',str(exe)]
                if os.name!='nt': command+=['-lm']
                subprocess.run(command,check=True,timeout=90)
                for mode in range(6):
                    result=subprocess.run([str(exe),str(mode)],check=True,capture_output=True,
                                          text=True,timeout=30)
                    if profile:
                        assert 'calls=1 native=%d reference=%d' % (mode<3,mode>=3) in result.stderr,result.stderr
                        assert 'specialized=%d specialized_iter=%d' % (mode==0,3 if mode==0 else 0) in result.stderr,result.stderr
    print('Interleave: helper parity, all mask bits, full GPR/LS parity, guard/profile cases PASS')


if __name__=='__main__':
    main()
