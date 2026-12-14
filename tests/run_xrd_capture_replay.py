#!/usr/bin/env python3
"""Replay trusted local SPURCAP1 files; --self-test uses synthetic captures only."""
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
sys.path.insert(0, str(ROOT / 'tools'))
from xrd_native_capture_report import load, HEADER, EVENT

IMAGES = {0xA96F7BFCEB376D57: (20489, 29408), 0x6E7DE3E6FC4F280F: (20483, 26592),
          0x3459B0866D6A73E2: (20484, 26592),
          0x11C79FF8C1948A26: (103, 55824),
          0xB60721C9C1AA64F2: (20493, 18320)}
B607 = 0xB60721C9C1AA64F2
LABELS = {0: 'matched', 1: 'mismatch', 2: 'malformed', 3: 'native-declined', 4: 'unsupported'}


def build(archive, headers, work, sanitize, only_b607=False):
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
    print(f'{len(verified)} archive checksums verified', flush=True)
    src = work / 'runtime/spu'
    inc = work / 'include/ps3emu'
    src.mkdir(parents=True)
    inc.mkdir(parents=True)
    sources = ['spu_native_xrd_b607_transform.h', 'spu_job_capture.h', 'spu_job_capture.c']
    if not only_b607:
        sources += ['spu_native_job_registry.h', 'spu_native_xrd_6e7_vertex.h',
                    'spu_native_xrd_6e7_job24.h', 'spu_native_xrd_a96_vertex.h',
                    'spu_native_xrd_a96_job28.h', 'spu_native_xrd_job_plan.h',
                    'spu_native_xrd_11c_ack.h']
    for name in sources:
        shutil.copyfile(ROOT / 'runtime/spu' / name, src / name)
    shutil.copyfile(headers / 'include/ps3emu/ps3_env_once.h', inc / 'ps3_env_once.h')
    cc = os.environ.get('CC', 'clang')
    flags = ['-std=gnu17', '-O1', '-mavx2', '-ffp-contract=off',
             '-I'+str(src), '-I'+str(headers / 'runtime/spu'), '-I'+str(headers / 'include')]
    objects, binaries = [], {}
    for fp, (_, size) in IMAGES.items():
        if only_b607 and fp != B607:
            continue
        d = archive / 'p5_feb16/spu' / f'spu_job_{fp:016X}'
        files = [d / 'spu_recomp.c', d / 'spu_recomp.h', d / f'spujob_{fp:016X}_{size}.bin']
        if not all(p.resolve() in verified for p in files):
            raise ValueError(f'archive manifest missing required file for {fp:016X}')
        obj = work / f'{fp:016X}.o'
        opt = ['-O0'] if fp == B607 else []
        subprocess.run([cc, *flags, *opt, '-I'+str(d), '-c', str(files[0]), '-o', str(obj)], check=True)
        objects.append(str(obj))
        binaries[fp] = files[2]
    # Instrument only our replay code, not the original lift objects.
    if sanitize:
        flags += ['-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer']
    if only_b607:
        flags += ['-DXRD_REPLAY_B607_ONLY']
    exe = work / 'replay'
    subprocess.run([cc, *flags, str(ROOT / 'tests/replay_xrd_capture.c'), *objects,
                    '-lm', '-o', str(exe)], check=True)
    return exe, binaries, cc, flags, objects, src


def clean_env():
    return {k: v for k, v in os.environ.items() if not k.startswith(('SPU_', 'PS3_SPU_', 'PS3RECOMP_', 'P5_'))}


def replay(exe, binaries, path):
    try:
        h, _, _, _ = load(path)
    except (OSError, ValueError) as e:
        return 'malformed', str(e)
    fp = h['fp_lo'] | h['fp_hi'] << 32
    if fp not in binaries or h['flags'] or not h['completed']:
        return 'unsupported', f'fp={fp:016X} flags={h["flags"]} completed={h["completed"]}'
    try:
        run = subprocess.run([str(exe), str(path), str(binaries[fp])], env=clean_env(),
                             capture_output=True, text=True, timeout=15)
    except subprocess.TimeoutExpired:
        return 'timeout', '15-second replay limit'
    return LABELS.get(run.returncode, 'crash'), (run.stdout + run.stderr).strip()


def self_test_b607(exe, binaries, cc, flags, objects, src, work):
    fixture = work / 'fixture-b607'
    # Link only the B607 lift for this independent fixture.
    subprocess.run([cc, *flags, '-DPS3RECOMP_SPU_NATIVE_CAPTURE=1',
                    str(ROOT / 'tests/test_xrd_b607_transform.c'), str(src / 'spu_job_capture.c'),
                    str(work / f'{B607:016X}.o'), '-lm', '-o', str(fixture)], check=True)
    directory = work / 'synthetic-b607'
    directory.mkdir()
    env = clean_env()
    env.update(SPU_NATIVE_CAPTURE='1', SPU_NATIVE_CAPTURE_IMAGES='20493',
               SPU_NATIVE_CAPTURE_LIMIT='32', SPU_NATIVE_CAPTURE_STRIDE='63',
               SPU_NATIVE_CAPTURE_DIR=str(directory))
    subprocess.run([str(fixture), str(binaries[B607])], env=env, check=True)
    files = sorted(directory.rglob('*.spcap'))
    if len(files) != 32:
        raise AssertionError(f'expected 32 B607 captures, got {len(files)}')
    for p in files:
        status, detail = replay(exe, binaries, p)
        if status != 'matched':
            raise AssertionError(f'{p.name}: {status}: {detail}')
    raw = bytearray(files[0].read_bytes())
    initial = HEADER.size + 2048 + 262144
    pos = initial
    put = None
    metadata = None
    while pos < len(raw):
        k, _, code, _, _, _, _, _, _, n = EVENT.unpack_from(raw, pos)
        if k == 4 and code == 0x40 and n == 16 and metadata is None:
            metadata = pos + EVENT.size
        if k == 4 and code == 0x20:
            put = pos + EVENT.size
            break
        pos += EVENT.size + n
    if put is None or metadata is None:
        raise AssertionError('missing B607 transfer')
    bad_put = bytearray(raw)
    bad_put[put] ^= 1
    bad_channel = bytearray(raw)
    bad_channel[initial+12] ^= 1
    abi = bytearray(raw)
    struct.pack_into('<I', abi, 8+14*4, 1)
    alias = bytearray(raw)
    struct.pack_into('<I', alias, 8+4*4, 24594)
    flagged = bytearray(raw)
    struct.pack_into('<I', flagged, 8+3*4, 1)
    bad_binary = bytearray(raw)
    bad_binary[HEADER.size+2048] ^= 1
    # Byte zero of the metadata is unobserved by this reference fixture.
    # The stricter candidate still declines it, before any native write.
    nonzero_metadata = bytearray(raw)
    nonzero_metadata[metadata] = 1
    cases = [(nonzero_metadata, 'native-declined'), (bad_put, 'mismatch'), (bad_channel, 'mismatch'), (abi, 'native-declined'),
             (alias, 'matched'), (flagged, 'unsupported'), (bad_binary, 'unsupported'),
             (raw[:-1], 'malformed')]
    for i, (data, expected) in enumerate(cases):
        path = work / f'b607-negative-{i}.spcap'
        path.write_bytes(data)
        status, detail = replay(exe, binaries, path)
        if status != expected:
            raise AssertionError(f'B607 case {i}: {status} != {expected}: {detail}')
    print('32 B607 synthetic captures matched; synthetic Release ID alias and 7 negative cases passed')


def self_test(exe, binaries, cc, flags, objects, src, work, only_b607=False):
    self_test_b607(exe, binaries, cc, flags, objects, src, work)
    if only_b607:
        return
    fixture = work / 'fixture'
    subprocess.run([cc, *flags, '-DPS3RECOMP_SPU_NATIVE_CAPTURE=1',
                    str(ROOT / 'tests/test_xrd_native_jobs.c'), str(src / 'spu_job_capture.c'),
                    *objects, '-lm', '-o', str(fixture)], check=True)
    directory = work / 'synthetic'
    directory.mkdir()
    env = clean_env()
    env.update(SPU_NATIVE_CAPTURE='1', SPU_NATIVE_CAPTURE_IMAGES='20489,20483,20484,103',
               SPU_NATIVE_CAPTURE_LIMIT='32', SPU_NATIVE_CAPTURE_STRIDE='1', SPU_NATIVE_CAPTURE_DIR=str(directory))
    for fp, (image, _) in IMAGES.items():
        if fp == B607:
            continue
        subprocess.run([str(fixture), str(binaries[fp]), str(image)], env=env, check=True)
    files = sorted(directory.rglob('*.spcap'))
    if len(files) != 128:
        raise AssertionError(f'expected 128 synthetic captures, got {len(files)}')
    for p in files:
        status, detail = replay(exe, binaries, p)
        if status != 'matched':
            raise AssertionError(f'{p.name}: {status}: {detail}')
    raw = bytearray(next(p for p in files if p.name.startswith("job-20489-")).read_bytes())
    initial = HEADER.size + 2048 + 262144
    put = None
    pos = initial
    while pos < len(raw):
        k, _, code, _, _, _, _, _, _, n = EVENT.unpack_from(raw, pos)
        if k == 4 and code == 0x20:
            put = pos + EVENT.size
            break
        pos += EVENT.size + n
    if put is None:
        raise AssertionError('no PUT in synthetic fixture')
    bad_put = bytearray(raw)
    bad_put[put] ^= 1
    bad_channel = bytearray(raw)
    bad_channel[initial+12] ^= 1
    flagged = bytearray(raw)
    struct.pack_into('<I', flagged, 8+3*4, 1)
    declined = bytearray(raw)
    struct.pack_into('<I', declined, 8+14*4, 20)
    bad_binary = bytearray(raw)
    bad_binary[HEADER.size+2048] ^= 1
    cases = [(bad_put, 'mismatch'), (bad_channel, 'mismatch'), (flagged, 'unsupported'),
             (declined, 'native-declined'), (bad_binary, 'unsupported'), (raw[:-1], 'malformed')]
    for i, (data, expected) in enumerate(cases):
        path = work / f'negative-{i}.spcap'
        path.write_bytes(data)
        actual, detail = replay(exe, binaries, path)
        if actual != expected:
            raise AssertionError(f'negative {i}: {actual} != {expected}: {detail}')
    # Registration IDs can differ between Debug and Release. Identity is fp/size.
    graphics = bytearray(next(p for p in files if p.name.startswith('job-00103-')).read_bytes())
    struct.pack_into('<I', graphics, 8+4*4, 152)
    alias = work / 'release-alias.spcap'
    alias.write_bytes(graphics)
    status, detail = replay(exe, binaries, alias)
    if status != 'matched':
        raise AssertionError(f'release image 152 alias: {status}: {detail}')
    # Change only the captured ABI tag, not the reference LS/channel data.
    struct.pack_into('<I', graphics, 8+14*4, 32)
    alias.write_bytes(graphics)
    status, detail = replay(exe, binaries, alias)
    if status != 'native-declined':
        raise AssertionError(f'graphics ABI guard: {status}: {detail}')
    print('128 synthetic captures matched; release-ID alias passed; 7 negative cases classified correctly')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('archive', type=Path, help='extracted user-supplied archive')
    ap.add_argument('captures', nargs='*', type=Path)
    ap.add_argument('--headers', type=Path, default=ROOT)
    ap.add_argument('--sanitize', action='store_true')
    ap.add_argument('--self-test', action='store_true')
    ap.add_argument('--only-20493', action='store_true', help='build only the B607 reference and replay')
    args = ap.parse_args()
    if args.self_test == bool(args.captures):
        ap.error('supply capture paths OR --self-test')
    with tempfile.TemporaryDirectory(prefix='xrd-capture-replay-') as tmp:
        work = Path(tmp)
        exe, binaries, cc, flags, objects, src = build(args.archive, args.headers.resolve(), work, args.sanitize, args.only_20493)
        if args.self_test:
            self_test(exe, binaries, cc, flags, objects, src, work, args.only_20493)
            return 0
        files = sorted({p for root in args.captures for p in (root.rglob('*.spcap') if root.is_dir() else [root])})
        counts = Counter()
        for path in files:
            status, detail = replay(exe, binaries, path)
            counts[status] += 1
            print(f'{path}: {status}: {detail}', flush=True)
        print('summary:', dict(counts))
        print('Matched means replayed recorded reads and matching writes; not concurrent guest correctness or FPS.')
        return int(not counts['matched'] or any(counts[k] for k in ('mismatch', 'malformed', 'crash', 'timeout')))


if __name__ == '__main__':
    sys.exit(main())
