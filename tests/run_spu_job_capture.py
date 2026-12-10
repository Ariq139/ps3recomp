#!/usr/bin/env python3
"""Linux/Clang standalone capture regression, optionally with archived headers."""
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HEADERS = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else ROOT
spec = importlib.util.spec_from_file_location('report', ROOT / 'tools/xrd_native_capture_report.py')
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)

with tempfile.TemporaryDirectory(prefix='spu-capture-test-') as work:
    w = Path(work)
    src = w / 'runtime/spu'
    inc = w / 'include/ps3emu'
    src.mkdir(parents=True)
    inc.mkdir(parents=True)
    for f in ('spu_job_capture.c', 'spu_job_capture.h'):
        shutil.copyfile(ROOT / 'runtime/spu' / f, src / f)
    shutil.copyfile(HEADERS / 'include/ps3emu/ps3_env_once.h', inc / 'ps3_env_once.h')
    cc = os.environ.get('CC', 'clang')
    flags = ['-std=gnu17', '-O1', '-g', '-fsanitize=address,undefined',
             '-fno-omit-frame-pointer', '-I' + str(src), '-I' + str(HEADERS / 'runtime/spu'),
             '-I' + str(HEADERS / 'include')]
    exe = w / 'test_capture'
    subprocess.run([cc, *flags, '-DPS3RECOMP_SPU_NATIVE_CAPTURE=1',
                    str(ROOT / 'tests/test_spu_job_capture.c'), str(src / 'spu_job_capture.c'),
                    '-pthread', '-o', str(exe)], check=True)
    subprocess.run([cc, *flags, '-DPS3RECOMP_SPU_NATIVE_CAPTURE=0', '-c',
                    str(src / 'spu_job_capture.c'), '-o', str(w / 'disabled.o')], check=True)
    assert b'spu_job_capture_' not in subprocess.check_output(['nm', str(w / 'disabled.o')])

    def run(name, mode, extra, *args):
        directory = w / name
        directory.mkdir()
        env = {k: v for k, v in os.environ.items() if not k.startswith('SPU_NATIVE_CAPTURE')}
        env.update(SPU_NATIVE_CAPTURE='1', SPU_NATIVE_CAPTURE_IMAGES='123',
                   SPU_NATIVE_CAPTURE_STRIDE='1', SPU_NATIVE_CAPTURE_DIR=str(directory))
        env.update(extra)
        subprocess.run([str(exe), mode, *map(str, args)], env=env, check=True)
        return sorted(directory.rglob('*.spcap'))

    def read_all(paths):
        captures = [report.load(p) for p in paths]
        seq = [c[0][k] for c in captures for k in ('begin_seq', 'end_seq')]
        assert len(seq) == len(set(seq))
        for h, regs, ls, events in captures:
            assert h['fp_lo'] | h['fp_hi'] << 32 == 0xD4E4B583FBCFDE8B
            assert struct.unpack_from('<I', regs, 3*16)[0] == 0x3fbc0
            assert ls[0x2000] == 0x7a
            transfers = [e for e in events if e[0] == 4]
            assert transfers[-1][2:] == (0x20, 0, 0x2000, 0x200000, 16, 0, b'\x5a'+bytes(15))
            if not h['flags'] & 4:
                assert transfers[0][2] == 0x40 and transfers[0][-1] == b'\x7a'+bytes(15)
        return captures

    modes = run('modes', 'modes', {'SPU_NATIVE_CAPTURE_LIMIT': '5',
                                  'SPU_NATIVE_CAPTURE_MAX_BYTES': '524288'})
    assert len(modes) == 5
    assert [c[0]['flags'] for c in read_all(modes)] == [0, 4, 8, 2, 1]
    threads = read_all(run('threads', 'threads', {'SPU_NATIVE_CAPTURE_IMAGES': '123,124',
                                                'SPU_NATIVE_CAPTURE_LIMIT': '7', 'SPU_NATIVE_CAPTURE_STRIDE': '2'}))
    assert sum(c[0]['image'] == 123 for c in threads) == 7
    assert sum(c[0]['image'] == 124 for c in threads) == 7
    arm = w / 'armed'
    assert len(read_all(run('arm', 'arm', {'SPU_NATIVE_CAPTURE_LIMIT': '3',
                                          'SPU_NATIVE_CAPTURE_ARM_FILE': str(arm)}, arm))) == 3
    assert not run('off', 'modes', {'SPU_NATIVE_CAPTURE': '0'})
    assert not run('invalid', 'modes', {'SPU_NATIVE_CAPTURE_IMAGES': '123,123'})
    budget = run('budget', 'threads', {'SPU_NATIVE_CAPTURE_IMAGES': '123,124',
                                      'SPU_NATIVE_CAPTURE_TOTAL_MB': '8', 'SPU_NATIVE_CAPTURE_LIMIT': '500'})
    assert len(budget) > 2 and sum(p.stat().st_size for p in budget) <= 8*1024*1024
    read_all(budget)
    good = modes[0].read_bytes()
    for raw in (good[:-1], good + b'x', b'INVALID!'+good[8:]):
        bad = w / 'bad.spcap'
        bad.write_bytes(raw)
        try:
            report.load(bad)
        except ValueError:
            pass
        else:
            raise AssertionError('malformed capture accepted')
    print('capture writer/reader regression passed (flags, payloads, arm, threads, budget, disabled, corrupt framing)')
