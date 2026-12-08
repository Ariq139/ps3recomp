#!/usr/bin/env python3
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
root=Path(__file__).resolve().parents[1]
cc=os.environ.get('CC') or shutil.which('clang') or shutil.which('cc')
if not cc: raise SystemExit('C compiler required')
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/('test.exe' if os.name=='nt' else 'test')
    subprocess.run([cc,'-std=gnu17','-O2','-UNDEBUG',str(root/'tests/test_gcm_async_present_gate.c'),'-o',str(exe)],check=True,timeout=60)
    subprocess.run([str(exe)],check=True,timeout=10)
