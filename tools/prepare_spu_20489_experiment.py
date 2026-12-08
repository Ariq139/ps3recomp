#!/usr/bin/env python3
"""Prepare local source-pinned manifests for the A96 geometry experiments."""
import argparse
import hashlib
import json
from pathlib import Path
from outline_spu_loop import outline
from spu_geometry_opts import load_plan

FUNCTION='p5_job_A96F7BFC_spu_func_00000040'
SOURCE='spu_job_A96F7BFCEB376D57/spu_recomp.c'
LOOPS={
 'geometry1':(0x654,0x658,0x1324,(103,104)),
 'geometry2':(0x2dfc,0x2e00,0x3ad0,(103,104)),
 'cull1':(0x16a0,0x16a0,0x19c8,(38,39)),
 'cull2':(0x2538,0x2538,0x2860,(39,38)),
 'divide1':(0x320,0x320,0x348,None),
 'divide2':(0x3a0,0x3a0,0x3c8,None),
 'divide3':(0x2300,0x2300,0x2328,None),
 'divide4':(0x2388,0x2388,0x23b0,None),
 'divide5':(0x2bb8,0x2bb8,0x2be0,None),
 'divide6':(0x2c60,0x2c60,0x2c88,None),
}
IMAGE_SHA='1ac8938cabbd1e7ee5b459f54860b9055acc197dccc5189a9bb157c82b1d5b20'

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True,help='local work directory')
    p.add_argument('--image',type=Path,help='local raw 29408-byte job for mask hints')
    p.add_argument('--mode',choices=('CAPTURE','NATIVE'),default='CAPTURE')
    p.add_argument('--loops',nargs='+',choices=tuple(LOOPS),default=list(LOOPS))
    p.add_argument('--image-id',type=lambda x:int(x,0),default=20489)
    p.add_argument('--features',nargs='*',choices=('masks','fusion','loads','arithmetic','pair'),default=[])
    p.add_argument('--interleave',action='store_true')
    p.add_argument('--division',action='store_true')
    p.add_argument('--captures',type=Path,help='local directory of loop-name/*.bin captures')
    p.add_argument('--compiler')
    a=p.parse_args()
    raw=a.source.read_bytes()
    sha=hashlib.sha256(raw).hexdigest()
    if len(set(a.loops))!=len(a.loops): p.error('duplicate loop')
    image=a.image.read_bytes() if a.image else b''
    if image and (len(image)!=29408 or hashlib.sha256(image).hexdigest()!=IMAGE_SHA):
        p.error('raw job image identity differs')
    if a.mode=='NATIVE' and not a.captures: p.error('NATIVE requires real captures')
    if a.mode=='NATIVE' and set(a.features)&{'masks','fusion'} and not image:
        p.error('mask predictions require the exact local raw image')
    a.output.mkdir(parents=True,exist_ok=True)
    rows=[]
    chained=raw
    for name in a.loops:
        start,entry,end,regs=LOOPS[name]
        features=['division'] if name.startswith('divide') and a.division else (
            a.features if name.startswith('geometry') else [])
        opts={}
        plan=None
        if a.mode=='NATIVE' and features:
            path=a.output/(name+'.geometry.json')
            masks={hex(i):image[i:i+16].hex() for i in range(0x6590,0x6910,16)} if image and set(features)&{'masks','fusion'} else {}
            path.write_text(json.dumps({'features':features,'masks':masks},indent=2)+'\n')
            plan=load_plan(path)
            opts['geometry_plan']=str(path.resolve())
        interleave=regs if a.mode=='NATIVE' and a.interleave else None
        if interleave: opts['interleave_shufb']=list(interleave)
        # Preview the actual chain without publishing native sources.
        chained,info=outline(chained,FUNCTION,start,entry,end,a.mode,
                            interleave_shufb=interleave,geometry=plan)
        row=dict(source=SOURCE,sha256=sha,function=FUNCTION,start=hex(start),
                 entry=hex(entry),exit=hex(end),image=a.image_id,mode=a.mode,**opts)
        if a.mode=='NATIVE':
            captures=sorted((a.captures/name).glob('*.bin'))
            if not captures: p.error('missing real capture corpus for '+name)
            row['captures']=[str(x.resolve()) for x in captures]
            if a.compiler: row['compiler']=a.compiler
        rows.append(row)
        print(name,hex(entry),info['instructions'],info.get('geometry_sites',{}))
    dest=a.output/'manifest.json'
    dest.write_text(json.dumps(rows,indent=2)+'\n')
    print(dest)

if __name__=='__main__':
    main()
