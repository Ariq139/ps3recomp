#!/usr/bin/env python3
"""Compose native vertex, index and packet candidates in one offline replay.

Only captured staged inputs and GET payloads are fed to the model. PUTs
are oracles; neither captured vertex outputs nor kept counts are reused.
DMA-visible LS ring bytes recover RSX post-return padding; no runtime equivalence.
"""
import argparse
from collections import Counter
import os
from pathlib import Path
import struct
import subprocess
import tempfile
from run_xrd_live_vertex_replay import ROOT, SHAPES, load, be32, fixture


def canonical_image(h):
    # Image IDs are diagnostic, not binary identity. Allow a Release alias
    # only if the same known fingerprint/size is present; replay remains offline.
    fp = h['fp_lo'] | h['fp_hi'] << 32
    return next((image for image, (known, size, *_) in SHAPES.items()
                 if fp == known and h['bin_size'] == size), None)


def combined_fixture(h, ls, events):
    image = canonical_image(h)
    if image is None:
        raise ValueError('unsupported fingerprint or image size')
    h = dict(h, image=image)
    # Retain the independently checked capture framing/vertex schedule.
    # C preflight now decodes the complete staged LS and descriptor itself.
    fixture(h, ls, events)
    transfers = [(code, ea, n, tag, lsa, data) for kind, _, code, _, lsa, ea, n, tag, data in events if kind == 4]
    if not transfers or len(transfers)>16384:
        raise ValueError('invalid transfer count')
    out = bytearray(struct.pack('<4I', image, h['bin_size'], h['job_ea'], len(transfers)))
    out.extend(ls)
    for op,ea,n,tag,lsa,data in transfers:
        if op not in (0x20,0x40) or ea>0xffffffff or n!=len(data) or not 0<n<=8160 or tag!=(3 if op==0x40 else 0):
            raise ValueError('unsupported transfer')
        out.extend(struct.pack('<5I',op,ea,n,tag,lsa))
        out.extend(data)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('captures',type=Path)
    ap.add_argument('--sanitize',action='store_true')
    ap.add_argument('--exe',type=Path)
    ap.add_argument('--image',type=int,choices=SHAPES,action='append')
    args=ap.parse_args()
    paths=sorted(args.captures.rglob('*.spcap')) if args.captures.is_dir() else [args.captures]
    selected=set(args.image or SHAPES)
    totals=Counter();errors=0
    with tempfile.TemporaryDirectory(prefix='xrd-live-combined-') as tmp:
        exe=args.exe.resolve() if args.exe else Path(tmp)/('replay.exe' if os.name=='nt' else 'replay')
        if not args.exe:
            flags=['-std=c11','-O2','-DSPU_SCALAR_HELPERS','-ffp-contract=off','-I'+str(ROOT/'include')]
            if args.sanitize:flags+=['-g','-fsanitize=address,undefined','-fno-omit-frame-pointer']
            subprocess.run([os.environ.get('CC','clang'),*flags,str(ROOT/'tests/replay_xrd_live_combined.c'),'-o',str(exe),'-lm'],check=True)
        for path in paths:
            try:
                h,_,ls,events=load(path);im=canonical_image(h)
                if im not in selected:
                    if im is None and h['image'] in selected:
                        raise ValueError('selected diagnostic ID has unexpected fingerprint or size')
                    continue
                payload=combined_fixture(h,ls,events)
                totals[im,'captures']+=1
                r=subprocess.run([str(exe)],input=payload,capture_output=True,timeout=15)
                if r.returncode:
                    totals[im,'mismatch']+=1
                    print(path.name,r.stderr.decode(errors='replace').strip().replace('\n','; '))
                else:
                    parts=r.stdout.decode().split()
                    if len(parts)!=15 or parts[0]!='matched':raise ValueError('invalid replay output')
                    totals[im,'match']+=1
                    for j in range(1,len(parts),2):totals[im,parts[j+1]]+=int(parts[j])
            except (OSError,ValueError,subprocess.TimeoutExpired) as e:
                errors+=1;print(path.name,e)
    for im in sorted(selected):
        print(im,', '.join(f'{k}={totals[im,k]}' for k in ('captures','match','mismatch','vertices','input_indices','kept_indices','transfers','packets','semantic','padding')))
    print(f'input errors={errors}; all DMA payload bytes compared, including command padding; not full LS/channel equality')
    return int(bool(errors or any(not totals[im,'captures'] or totals[im,'mismatch'] for im in selected)))

if __name__=='__main__':
    raise SystemExit(main())
