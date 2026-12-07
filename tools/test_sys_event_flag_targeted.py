#!/usr/bin/env python3
"""Compile and run real event flag syscalls with the existing optimization profile."""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'runtime/syscalls/tests/test_sys_event_flag_targeted.c'
windows = os.name == 'nt'
compiler = os.environ.get('CC', 'clang-cl' if windows else 'cc')
msvc_style = Path(compiler).stem.lower() in ('clang-cl', 'cl')
if not shutil.which(compiler):
    raise SystemExit(f'compiler {compiler!r} not found')
includes = [ROOT / 'include', ROOT / 'runtime', ROOT / 'runtime/syscalls']

with tempfile.TemporaryDirectory(prefix='sys-event-flag-') as tmp:
    for profile in (0, 1):
        binary = Path(tmp) / (f'test{profile}.exe' if windows else f'test{profile}')
        if msvc_style:
            command = [compiler, '/nologo', '/std:c17', '/O2', '/UNDEBUG',
                       '/D_CRT_SECURE_NO_WARNINGS', f'/DPS3RECOMP_OPTIMIZE={profile}',
                       *('/I' + str(i) for i in includes), str(SOURCE), '/Fe' + str(binary)]
        else:
            command = [compiler, '-std=gnu17', '-O2', '-UNDEBUG',
                       f'-DPS3RECOMP_OPTIMIZE={profile}',
                       *('-I' + str(i) for i in includes), str(SOURCE),
                       *([] if windows else ['-pthread']), '-o', str(binary)]
        subprocess.run(command, check=True, timeout=180, cwd=tmp)
        for attempt in range(3):
            run = subprocess.run([str(binary)], cwd=tmp, timeout=30, capture_output=True, text=True)
            print(f'profile {profile}: {run.stdout.strip()}', flush=True)
            if run.returncode != 0:
                print(run.stderr[-2000:])
                raise SystemExit(f'test_sys_event_flag_targeted failed (exit {run.returncode:#x}) on run {attempt + 1}')
print('PASS')
