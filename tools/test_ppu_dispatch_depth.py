#!/usr/bin/env python3
"""ps3_indirect_call's recursion guard counts per coroutine, not per thread.

Builds the real runtime/ppu/ppu_loader.cpp with
runtime/ppu/tests/test_ppu_dispatch_depth.cpp: 5000 host coroutines each end
five indirect calls deep by switching away, the home side saves and restores
the count through ps3_ppu_dispatch_depth_slot() around each switch, and an
indirect call on the home thread must still run afterwards.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_ppu_scaffold import stub_header  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


def main():
    if os.name == 'nt':
        print('SKIP: fixture uses POSIX ucontext')
        return
    with tempfile.TemporaryDirectory(prefix='ppu-dispatch-depth-') as tmp:
        tmp = Path(tmp)
        (tmp / 'ppu_recomp.h').write_text(stub_header())
        binary = tmp / 'test'
        flags = ['-Wl,-dead_strip'] if sys.platform == 'darwin' else ['-Wl,--gc-sections', '-pthread', '-ldl']
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('PPU_', 'PS3_', 'PS3RECOMP_', 'SPU_', 'SPURS_'))
               and k not in ('BCTRL_RING', 'FLOW_FORCE_RTCFG')}
        # Retain the original unoptimized regression as well as the actual
        # optimized site-cache path. No diagnostic should force a slow path.
        for optimize in (0,1):
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O1', '-w',
                            '-ffunction-sections', '-fdata-sections',
                            '-DPS3RECOMP_OPTIMIZE='+str(optimize),
                            '-I' + str(tmp), '-I' + str(ROOT / 'include'), '-I' + str(ROOT / 'runtime/platform'),
                            str(ROOT / 'runtime/ppu/ppu_loader.cpp'),
                            str(ROOT / 'runtime/ppu/tests/test_ppu_dispatch_depth.cpp'),
                            *flags, '-o', str(binary)], check=True)
            for mode in (('0','1') if optimize else ('0',)):
                r = subprocess.run([str(binary)], env=dict(env, PPU_ICALL_SITE_CACHE=mode),
                                   capture_output=True, text=True, timeout=60)
                print(r.stdout, end='')
                if r.returncode:
                    sys.stderr.write(r.stderr[-2000:])
                    raise SystemExit('FAIL: indirect-call depth/site cache regression (mode '+mode+')')
        print('PASS: indirect-call depth is kept per coroutine')


if __name__ == '__main__':
    main()
