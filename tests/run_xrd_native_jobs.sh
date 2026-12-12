#!/bin/sh
# Run from a checkout, using an extracted user-supplied XRD archive.
set -eu
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "usage: sh tests/run_xrd_native_jobs.sh EXTRACTED_ARCHIVE [HEADER_SOURCE_ROOT]" >&2
    exit 2
fi
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
archive=$(CDPATH= cd -- "$1" && pwd)
headers=${2:-$repo}
cc=${CC:-clang}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
python3 - "$archive" <<'PY'
import hashlib
import pathlib
import sys
root = pathlib.Path(sys.argv[1]).resolve()
count = 0
for line in (root / 'SHA256SUMS.txt').read_text().splitlines():
    if not line.strip():
        continue
    digest, name = line.split(maxsplit=1)
    path = (root / name.lstrip('*').replace('\\', '/')).resolve()
    if not path.is_relative_to(root) or hashlib.sha256(path.read_bytes()).hexdigest().lower() != digest.lower():
        raise SystemExit(f'checksum mismatch: {name}')
    count += 1
if not count:
    raise SystemExit('empty manifest')
print(f'{count} archive checksums verified')
PY
for fp in A96F7BFCEB376D57 6E7DE3E6FC4F280F 3459B0866D6A73E2 11C79FF8C1948A26; do
    d="$archive/p5_feb16/spu/spu_job_$fp"
    "$cc" -std=gnu17 -O1 -mavx2 -ffp-contract=off \
        -I"$headers/runtime/spu" -I"$headers/include" -I"$d" \
        -c "$d/spu_recomp.c" -o "$work/$fp.o"
done
# Use exactly the same helper/context headers for both candidates and lifts.
cp "$repo/runtime/spu/spu_native_xrd_6e7_vertex.h" "$repo/runtime/spu/spu_native_xrd_6e7_job24.h" "$work/"
cp "$repo/runtime/spu/spu_native_xrd_a96_vertex.h" "$repo/runtime/spu/spu_native_xrd_a96_job28.h" "$work/"
cp "$repo/runtime/spu/spu_native_xrd_job_plan.h" "$repo/runtime/spu/spu_native_job_registry.h" "$work/"
cp "$repo/runtime/spu/spu_job_capture.h" "$repo/runtime/spu/spu_native_xrd_11c_ack.h" "$work/"
"$cc" -std=gnu17 -O1 -mavx2 -ffp-contract=off \
    -I"$work" -I"$headers/runtime/spu" -I"$headers/include" \
    "$repo/tests/test_xrd_native_jobs.c" "$work/A96F7BFCEB376D57.o" \
    "$work/6E7DE3E6FC4F280F.o" "$work/3459B0866D6A73E2.o" "$work/11C79FF8C1948A26.o" -lm -o "$work/replay"
"$work/replay" "$archive/p5_feb16/spu/spu_job_A96F7BFCEB376D57/spujob_A96F7BFCEB376D57_29408.bin" 20489
"$work/replay" "$archive/p5_feb16/spu/spu_job_6E7DE3E6FC4F280F/spujob_6E7DE3E6FC4F280F_26592.bin" 20483
"$work/replay" "$archive/p5_feb16/spu/spu_job_3459B0866D6A73E2/spujob_3459B0866D6A73E2_26592.bin" 20484
"$work/replay" "$archive/p5_feb16/spu/spu_job_11C79FF8C1948A26/spujob_11C79FF8C1948A26_55824.bin" 103
