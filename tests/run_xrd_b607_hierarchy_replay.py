#!/usr/bin/env python3
"""Compare captured B607 local/world matrix arithmetic, not full DMA replay.

The observed metadata/TRS GET addresses define the visited node set. The
root parent comes from staged input list entry 5; recorded PUTs are used
only as comparison oracles. Missing links and all other transfers are
reported as unmodeled, not silently accepted as a complete job.
"""
import argparse
from collections import Counter
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from xrd_native_capture_report import load, be32

FP = 0xB60721C9C1AA64F2
SIZE = 18320


def fixture(h, ls, events):
    if (h['fp_lo'] | h['fp_hi'] << 32) != FP or h['bin_size'] != SIZE:
        raise ValueError('wrong identity')
    if (h['flags'] or not h['completed'] or not h['halted'] or h['status']
            or h['entry_pc'] or h['exit_pc'] != 0x3ff00 or h['abi_flags'] != 3
            or h['abi_tag'] or h['manager_iface'] or h['manager_slot']
            or h['manager_entry'] != 0x3ff10 or h['desc_size'] != 256
            or h['desc_ls'] != 0x3fc00 or h['ctx_ls'] != 0x3fbc0):
        raise ValueError('unsupported capture or ABI')
    d = ls[h['desc_ls']:h['desc_ls'] + 256]
    io = be32(ls, h['ctx_ls'])
    if (io != (SIZE + 1023) & ~1023 or int.from_bytes(d[10:12], 'big') != 64
            or be32(d, 0x30) != 192 or be32(d, 0x58) != 64):
        raise ValueError('unsupported staged input list')
    spans = [be32(d, off) for off in range(0x30, 0x70, 8)]
    if any(not n or n > 16384 for n in spans):
        raise ValueError('invalid staged input length')
    extent = sum((n + 15) & ~15 for n in spans)
    if extent > be32(d, 0x14) or io + extent > h['ctx_ls']:
        raise ValueError('staged input list exceeds bounds')
    p = ls[io:io + 192]
    root = be32(p, 0x14)
    if be32(p, 0) != 2 or not be32(p, 0xbc) & 4 or be32(p, 4) + 16 != be32(d, 0x5c):
        raise ValueError('unsupported root or parent binding')
    pos = io + sum((n + 15) & ~15 for n in spans[:5])
    parent = ls[pos:pos + 64]
    transfers = [e for e in events if e[0] == 4]
    records = []
    for i, e in enumerate(transfers):
        if (e[2], e[7], e[6]) != (0x40, 4, 48):
            continue
        if i < 1 or i + 2 >= len(transfers) or e[5] < 144:
            raise ValueError('truncated matrix group')
        base = e[5] - 144
        meta, local, world = transfers[i-1], transfers[i+1], transfers[i+2]
        if ((meta[2], meta[5], meta[6], meta[7]) != (0x40, base+192, 16, 3)
                or (local[2], local[5], local[6], local[7]) != (0x20, base+80, 64, 6)
                or (world[2], world[5], world[6], world[7]) != (0x20, base+16, 64, 6)
                or any(t[1] != 0x58 for t in (meta, e, local, world))
                or base > 0xffffffff-207):
            raise ValueError('unexpected matrix group')
        records.append(struct.pack('<I', base) + meta[-1] + e[-1] + local[-1] + world[-1])
    if not records or len(records) > 8192 or be32(p, 0x14) != transfers[0][5] - 192:
        raise ValueError('invalid matrix count or root')
    return struct.pack('<2I', len(records), root) + parent + b''.join(records), len(records), len(transfers) - 4*len(records)


def captures(path, tmp):
    if path.is_file() and zipfile.is_zipfile(path):
        target = Path(tmp) / 'capture.spcap'
        with zipfile.ZipFile(path) as archive:
            for info in sorted(archive.infolist(), key=lambda i: i.filename):
                if not info.filename.endswith('.spcap') or 'job-20493-' not in info.filename:
                    continue
                if info.file_size > 8 * 1024 * 1024:
                    raise ValueError('capture exceeds maximum size')
                target.write_bytes(archive.read(info))
                yield info.filename, target
    else:
        for file in sorted(path.rglob('*.spcap')) if path.is_dir() else [path]:
            yield str(file), file


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('captures', type=Path)
    ap.add_argument('--exe', type=Path)
    ap.add_argument('--sanitize', action='store_true')
    args = ap.parse_args()
    totals = Counter()
    with tempfile.TemporaryDirectory(prefix='xrd-b607-hierarchy-') as tmp:
        exe = args.exe.resolve() if args.exe else Path(tmp)/('replay.exe' if os.name == 'nt' else 'replay')
        if not args.exe:
            flags = ['-std=c11', '-O2', '-DSPU_SCALAR_HELPERS', '-ffp-contract=off', '-I'+str(ROOT/'include')]
            if args.sanitize:
                flags += ['-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer']
            subprocess.run([os.environ.get('CC', 'clang'), *flags,
                str(ROOT/'tests/replay_xrd_b607_hierarchy.c'), '-o', str(exe), '-lm'], check=True)
        for name, path in captures(args.captures, tmp):
            try:
                h, _, ls, events = load(path)
                if (h['fp_lo'] | h['fp_hi'] << 32) != FP:
                    continue
                totals['captures'] += 1
                payload, n, other = fixture(h, ls, events)
                run = subprocess.run([str(exe)], input=payload, capture_output=True, timeout=15)
                if run.returncode:
                    raise ValueError(run.stderr.decode(errors='replace').strip() or 'matrix replay failed')
                parts = run.stdout.decode().split()
                if len(parts) != 10 or parts[0] != 'matched' or int(parts[1]) != n or int(parts[4]) != n:
                    raise ValueError('invalid replay output')
                totals['matched'] += 1
                totals['local matrices'] += n
                totals['world matrices'] += n
                totals['omitted links'] += int(parts[7])
                totals['other DMA transfers'] += other
            except (ValueError, OSError, subprocess.TimeoutExpired) as exc:
                totals['failures'] += 1
                print(name, exc, file=sys.stderr)
    print(', '.join(f'{k}={totals[k]}' for k in ('captures','matched','local matrices','world matrices','omitted links','other DMA transfers','failures')))
    print('Stage-isolated matrix arithmetic only; visitation, additional transfers, and runtime remain unverified.')
    return int(bool(totals['failures'] or not totals['matched']))


if __name__ == '__main__':
    raise SystemExit(main())
