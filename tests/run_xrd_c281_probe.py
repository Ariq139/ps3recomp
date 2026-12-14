#!/usr/bin/env python3
"""Image 20482 reference-only replay and rejected position-model regression."""
import argparse
from collections import Counter
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FP = 'C2810FE1F32B0D47'
LABELS = {5: 'reference-matched', 1: 'mismatch', 2: 'malformed', 4: 'unsupported'}
INITIAL = 160 + 2048 + 262144
EVENT = struct.Struct('<10I')


def build(archive, headers, work, fixture):
    archive = archive.resolve()
    verified = set()
    for line in (archive / 'SHA256SUMS.txt').read_text().splitlines():
        if not line.strip():
            continue
        digest, name = line.split(maxsplit=1)
        p = (archive / name.lstrip('*').replace('\\', '/')).resolve()
        if not p.is_relative_to(archive) or hashlib.sha256(p.read_bytes()).hexdigest() != digest.lower():
            raise ValueError(f'archive checksum mismatch: {name}')
        verified.add(p)
    d = archive / 'p5_feb16/spu' / f'spu_job_{FP}'
    binary = d / f'spujob_{FP}_25696.bin'
    if not all(p.resolve() in verified for p in (binary, d/'spu_recomp.c', d/'spu_recomp.h')):
        raise ValueError('archive manifest missing required C281 files')
    print(f'{len(verified)} archive checksums verified', flush=True)
    cc = os.environ.get('CC', 'clang')
    flags = ['-std=gnu17', '-mavx2', '-ffp-contract=off',
             '-I'+str(headers/'runtime/spu'), '-I'+str(headers/'include')]
    ref = work / 'reference.o'
    subprocess.run([cc, *flags, '-O0', '-I'+str(d), '-c', str(d/'spu_recomp.c'), '-o', str(ref)], check=True)
    flags += ['-O1', '-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer']
    exe = work / 'replay'
    subprocess.run([cc, *flags, str(ROOT/'tests/replay_xrd_c281_capture.c'), str(ref), '-lm', '-o', str(exe)], check=True)
    if fixture:
        src = work/'runtime/spu'
        inc = work/'include/ps3emu'
        src.mkdir(parents=True)
        inc.mkdir(parents=True)
        for name in ('spu_job_capture.h', 'spu_job_capture.c'):
            shutil.copyfile(ROOT/'runtime/spu'/name, src/name)
        shutil.copyfile(headers/'include/ps3emu/ps3_env_once.h', inc/'ps3_env_once.h')
        subprocess.run([cc, *flags, '-I'+str(src), '-DPS3RECOMP_SPU_NATIVE_CAPTURE=1',
                        str(ROOT/'tests/test_xrd_c281_probe.c'), str(src/'spu_job_capture.c'),
                        str(ref), '-lm', '-o', str(work/'fixture')], check=True)
    return exe, binary


def clean_env():
    return {k:v for k,v in os.environ.items() if not k.startswith(('SPU_', 'PS3_SPU_', 'PS3RECOMP_', 'P5_'))}


def replay(exe, binary, path):
    try:
        r = subprocess.run([str(exe), str(path), str(binary)], env=clean_env(),
                           capture_output=True, text=True, timeout=15)
    except subprocess.TimeoutExpired:
        return 'timeout', '15-second replay limit'
    return LABELS.get(r.returncode, 'crash'), (r.stdout+r.stderr).strip()


def self_test(exe, binary, work):
    directory = work/'synthetic'
    directory.mkdir()
    env = clean_env()
    env.update(SPU_NATIVE_CAPTURE='1', SPU_NATIVE_CAPTURE_IMAGES='20482',
               SPU_NATIVE_CAPTURE_LIMIT='32', SPU_NATIVE_CAPTURE_STRIDE='1',
               SPU_NATIVE_CAPTURE_DIR=str(directory))
    subprocess.run([str(work/'fixture'), str(binary)], env=env, check=True)
    files = sorted(directory.rglob('*.spcap'))
    if len(files) != 32:
        raise AssertionError(f'expected 32 C281 captures, got {len(files)}')
    for p in files:
        status, detail = replay(exe, binary, p)
        if status != 'reference-matched':
            raise AssertionError(f'{p.name}: {status}: {detail}')
    raw = bytearray(files[0].read_bytes())
    put = None
    pos = INITIAL
    while pos < len(raw):
        k, _, code, _, _, _, _, _, _, n = EVENT.unpack_from(raw, pos)
        if k == 4 and code == 0x20:
            put = pos + EVENT.size
            break
        pos += EVENT.size + n
    if put is None:
        raise AssertionError('missing C281 PUT')
    bad_put = bytearray(raw)
    bad_put[put] ^= 1
    bad_channel = bytearray(raw)
    bad_channel[INITIAL+12] ^= 1
    flagged = bytearray(raw)
    struct.pack_into('<I', flagged, 8+3*4, 1)
    bad_binary = bytearray(raw)
    bad_binary[160+2048] ^= 1
    cases = [(bad_put, 'mismatch'), (bad_channel, 'mismatch'), (flagged, 'unsupported'),
             (bad_binary, 'unsupported'), (raw[:-1], 'malformed')]
    for i, (data, expected) in enumerate(cases):
        p = work/f'negative-{i}.spcap'
        p.write_bytes(data)
        actual, detail = replay(exe, binary, p)
        if actual != expected:
            raise AssertionError(f'negative {i}: {actual} != {expected}: {detail}')
    print('32 C281 reference-only captures and 5 negative cases passed; no native equivalence')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('archive', type=Path)
    ap.add_argument('captures', nargs='*', type=Path)
    ap.add_argument('--headers', type=Path, default=ROOT)
    ap.add_argument('--self-test', action='store_true')
    args = ap.parse_args()
    if args.self_test == bool(args.captures):
        ap.error('supply capture paths OR --self-test')
    with tempfile.TemporaryDirectory(prefix='xrd-c281-probe-') as tmp:
        work = Path(tmp)
        exe, binary = build(args.archive, args.headers.resolve(), work, args.self_test)
        if args.self_test:
            self_test(exe, binary, work)
            return 0
        paths = sorted({p for root in args.captures for p in (root.rglob('*.spcap') if root.is_dir() else [root])})
        counts = Counter()
        for p in paths:
            status, detail = replay(exe, binary, p)
            counts[status] += 1
            print(f'{p}: {status}: {detail}', flush=True)
        print('summary:', dict(counts), '; reference-matched is NOT native equivalence')
        return int(not counts['reference-matched'] or any(counts[k] for k in ('mismatch','malformed','crash','timeout')))


if __name__ == '__main__':
    sys.exit(main())
