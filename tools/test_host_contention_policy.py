#!/usr/bin/env python3
"""Test bounded dependency lookahead and opt-in host policy helpers."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[1]
cc=os.environ.get('CC') or shutil.which('clang') or shutil.which('cc')
if not cc: raise SystemExit('Set CC to a native C compiler')
with tempfile.TemporaryDirectory(prefix='host-contention-') as folder:
    exe=Path(folder)/('test.exe' if os.name=='nt' else 'test')
    subprocess.run([cc,'-std=gnu17','-O2','-UNDEBUG',
                    str(ROOT/'tests/test_host_contention_policy.c'),'-o',str(exe)],check=True,timeout=90)
    subprocess.run([str(exe)],check=True,timeout=30)
