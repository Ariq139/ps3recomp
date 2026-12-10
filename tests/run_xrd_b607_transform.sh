#!/bin/sh
# Standalone, archive-backed differential test (Linux/Clang, AVX2).
set -eu
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo 'usage: sh tests/run_xrd_b607_transform.sh EXTRACTED_ARCHIVE [HEADER_SOURCE_ROOT]' >&2
    exit 2
fi
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
archive=$(CDPATH= cd -- "$1" && pwd)
headers=$(CDPATH= cd -- "${2:-$repo}" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
cc=${CC:-clang}
python3 - "$archive" <<'PY'
import hashlib
from pathlib import Path
import sys
root = Path(sys.argv[1]).resolve()
verified = set()
for line in (root / 'SHA256SUMS.txt').read_text().splitlines():
    if not line.strip():
        continue
    digest, name = line.split(maxsplit=1)
    p = (root / name.lstrip('*').replace('\\', '/')).resolve()
    if not p.is_relative_to(root) or hashlib.sha256(p.read_bytes()).hexdigest() != digest.lower():
        raise SystemExit(f'archive checksum mismatch: {name}')
    verified.add(p)
d = root / 'p5_feb16/spu/spu_job_B60721C9C1AA64F2'
for name in ('spu_recomp.c', 'spu_recomp.h', 'spujob_B60721C9C1AA64F2_18320.bin'):
    if (d / name).resolve() not in verified:
        raise SystemExit(f'archive manifest missing {name}')
print(f'{len(verified)} archive checksums verified')
PY
d="$archive/p5_feb16/spu/spu_job_B60721C9C1AA64F2"
cp "$repo/runtime/spu/spu_native_xrd_b607_transform.h" "$repo/runtime/spu/spu_job_capture.h" "$work/"
# Keep the archived lift unchanged. Reference runs at -O0 for compile time;
# this is a correctness test, deliberately not a speed comparison.
"$cc" -std=gnu17 -O0 -mavx2 -ffp-contract=off \
    -I"$headers/runtime/spu" -I"$headers/include" -I"$d" \
    -c "$d/spu_recomp.c" -o "$work/reference.o"
"$cc" -std=gnu17 -O1 -mavx2 -ffp-contract=off -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$work" -I"$headers/runtime/spu" -I"$headers/include" \
    "$repo/tests/test_xrd_b607_transform.c" "$work/reference.o" -lm -o "$work/test"
"$work/test" "$d/spujob_B60721C9C1AA64F2_18320.bin"
