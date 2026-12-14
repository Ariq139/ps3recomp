#!/usr/bin/env python3
"""Isolated live-capture index hypothesis and semantic RSX packet replay.

Index replay uses captured vertex PUT bytes as input, not the candidate's
own output. Packet replay independently uses captured kept-index counts.
Neither test establishes complete-job or runtime equivalence.
"""
import argparse
from collections import Counter
import os
from pathlib import Path
import struct
import subprocess
import tempfile
from run_xrd_live_vertex_replay import ROOT, SHAPES, load, be32, fixture


def split(h, ls, events):
    image = h['image']
    vertices, prefix, _, _ = fixture(h, ls, events)
    ctx = h['ctx_ls']
    io, cache = be32(ls, ctx), be32(ls, ctx+4)
    p = ls[io:io+144]
    if cache+288 > ctx:
        raise ValueError('invalid cache span')
    matrix = ls[cache:cache+64]
    stride = SHAPES[image][3]
    transfers = [(code, ea, n, tag, data) for kind, _, code, _, _, ea, n, tag, data in events if kind == 4]
    v = b''.join(t[4] for t in transfers[:prefix] if t[0] == 0x20)
    if len(v) != vertices*stride:
        raise ValueError('incorrect vertex output size')
    xyz = b''.join(v[i:i+12] for i in range(0,len(v),stride))
    src, dst, count = (be32(p,x) for x in (0x4c,0x54,0x60))
    if not count or count%3 or count>196608:
        raise ValueError('unsupported index count')
    cmds = [be32(p,x) for x in (0x6c,0x7c,0x84)]
    indices, packets, kept, got = [], [], 0, []
    for op,ea,n,tag,data in transfers[prefix:]:
        if op == 0x40 and tag == 3 and not packets:
            indices.append((op,ea,n,data))
            got.append(data)
        elif op == 0x20 and tag == 0 and ea in cmds and ea:
            j = cmds.index(ea)
            if any(k==j for k,_ in packets):
                raise ValueError('duplicate publication')
            packets.append((j,data))
        elif op == 0x20 and tag == 0 and not packets and ea==dst+2*kept and n%2==0:
            indices.append((op,ea,n,data));kept+=n//2
        else:
            raise ValueError('unexpected suffix transfer')
    if not got or not packets or packets[0][0]!=0 or kept>count or kept%3:
        raise ValueError('invalid suffix geometry')
    ext=be32(p,0x78);pass2=be32(p,0x80)
    if [j for j,_ in packets]!=[0]+([1] if ext&255 else [])+([2] if pass2 else []):
        raise ValueError('unexpected publication passes')
    payload=bytearray(struct.pack('<6I',vertices,count,src,dst,int(bool(be32(p,0x68)&0x10000)),len(indices)))
    payload.extend(matrix);payload.extend(xyz)
    for op,ea,n,data in indices:
        payload.extend(struct.pack('<3I',op,ea,n));payload.extend(data)
    return len(indices),count,kept,p,payload,packets


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('captures',type=Path)
    ap.add_argument('--sanitize',action='store_true')
    ap.add_argument('--exe',type=Path)
    args=ap.parse_args()
    paths=sorted(args.captures.rglob('*.spcap')) if args.captures.is_dir() else [args.captures]
    totals=Counter();errors=0
    with tempfile.TemporaryDirectory(prefix='xrd-live-suffix-') as tmp:
        exe=args.exe.resolve() if args.exe else Path(tmp)/('replay.exe' if os.name=='nt' else 'replay')
        if not args.exe:
            flags=['-std=c11','-O2','-ffp-contract=off']
            if args.sanitize:flags+=['-g','-fsanitize=address,undefined','-fno-omit-frame-pointer']
            subprocess.run([os.environ.get('CC','clang'),*flags,str(ROOT/'tests/replay_xrd_live_suffix.c'),'-o',str(exe),'-lm'],check=True)
        for path in paths:
            try:
                h,_,ls,events=load(path)
                im=h['image']
                if im not in SHAPES:continue
                transfers,count,kept,p,payload,packets=split(h,ls,events)
                totals[im,'captures']+=1;totals[im,'indices']+=count;totals[im,'index DMA']+=transfers
                r=subprocess.run([str(exe),'index'],input=payload,capture_output=True,timeout=15)
                if r.returncode:
                    totals[im,'index mismatch']+=1
                    print(path.name,'index',r.stderr.decode(errors='replace').strip())
                else:totals[im,'index match']+=1;totals[im,'matched index DMA']+=transfers
                for j,b in packets:
                    r=subprocess.run([str(exe),'packet'],input=struct.pack('<4I',im,j,count if j else kept,len(b))+p+b,capture_output=True,timeout=15)
                    if r.returncode:
                        totals[im,'packet mismatch']+=1
                        print(path.name,'packet',j,r.stderr.decode(errors='replace').strip())
                    else:
                        totals[im,'packet match']+=1
                        parts=r.stdout.decode().split();totals[im,'semantic bytes']+=int(parts[1]);totals[im,'padding bytes']+=int(parts[4])
            except (OSError,ValueError,subprocess.TimeoutExpired) as e:
                errors+=1;print(path.name,e)
    for im in SHAPES:
        print(im,', '.join(f'{k}={totals[im,k]}' for k in ('captures','indices','index DMA','index match','index mismatch','matched index DMA','packet match','packet mismatch','semantic bytes','padding bytes')))
    print(f'input errors={errors}; index mismatches and unmodeled padding prohibit live activation')
    return int(bool(errors or any(not totals[im,'captures'] or totals[im,'index mismatch'] or totals[im,'packet mismatch'] for im in SHAPES)))

if __name__=='__main__':
    raise SystemExit(main())
