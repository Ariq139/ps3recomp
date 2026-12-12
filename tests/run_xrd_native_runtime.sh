#!/bin/sh
# Linux/Clang archive-backed staged-adapter test. No game binaries committed.
set -eu
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo 'usage: run_xrd_native_runtime.sh EXTRACTED_ARCHIVE [HEADER_SOURCE_ROOT]' >&2
    exit 2
fi
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
archive=$(CDPATH= cd -- "$1" && pwd)
headers=$(CDPATH= cd -- "${2:-$repo}" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
cc=${CC:-clang}
for fp in A96F7BFCEB376D57 6E7DE3E6FC4F280F 3459B0866D6A73E2; do
    d="$archive/p5_feb16/spu/spu_job_$fp"
    "$cc" -std=gnu17 -O0 -mavx2 -ffp-contract=off \
        -I"$headers/runtime/spu" -I"$headers/include" -I"$d" \
        -c "$d/spu_recomp.c" -o "$work/$fp.o"
done
"$cc" -std=gnu17 -O1 -mavx2 -ffp-contract=off -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -DPS3RECOMP_XRD_NATIVE_JOBS=1 -I"$repo/runtime/spu" \
    -I"$headers/runtime/spu" -I"$headers/include" \
    "$repo/tests/test_xrd_native_runtime.c" "$repo/runtime/spu/spu_native_xrd_runtime.c" \
    "$work/A96F7BFCEB376D57.o" "$work/6E7DE3E6FC4F280F.o" "$work/3459B0866D6A73E2.o" -lm -o "$work/test"
unset SPU_NATIVE_XRD_EXPERIMENTAL SPU_NATIVE_XRD_20489 SPU_NATIVE_XRD_20483 SPU_NATIVE_XRD_20484 PS3RECOMP_XRD_OPTIMIZE
for spec in '0 A96F7BFCEB376D57 29408' '1 6E7DE3E6FC4F280F 26592' '2 3459B0866D6A73E2 26592'; do
    set -- $spec
    binary="$archive/p5_feb16/spu/spu_job_$2/spujob_$2_$3.bin"
    SPU_NATIVE_XRD_EXPERIMENTAL=1 PS3RECOMP_XRD_OPTIMIZE=1 "$work/test" "$1" "$binary" 1
done
binary="$archive/p5_feb16/spu/spu_job_A96F7BFCEB376D57/spujob_A96F7BFCEB376D57_29408.bin"
PS3RECOMP_XRD_OPTIMIZE=1 "$work/test" 0 "$binary" 0
SPU_NATIVE_XRD_EXPERIMENTAL=1 PS3RECOMP_XRD_OPTIMIZE=1 SPU_NATIVE_XRD_20489=0 "$work/test" 0 "$binary" 0
SPU_NATIVE_XRD_EXPERIMENTAL=1 PS3RECOMP_XRD_OPTIMIZE=0 SPU_NATIVE_XRD_20489=1 "$work/test" 0 "$binary" 1
