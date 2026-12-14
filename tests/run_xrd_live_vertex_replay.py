#!/usr/bin/env python3
"""Replay the captured vertex DMA prefix, never the complete SPURS job."""
import argparse
from collections import Counter
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from xrd_native_capture_report import load, be32

SHAPES = {
    20482: (0xC2810FE1F32B0D47, 25696, 20, 20, 408, 3),
    20483: (0x6E7DE3E6FC4F280F, 26592, 24, 24, 340, 2),
    20484: (0x3459B0866D6A73E2, 26592, 28, 28, 280, 1),
    20489: (0xA96F7BFCEB376D57, 29408, 28, 20, 280, 8),
}

def schedule(src, dst, count, ss, ds, chunk):
    current = min(count, chunk)
    yield (0x40, src, (current * ss + 15) & ~15, 3)
    done = 0
    while done < count:
        if current == chunk:
            yield (0x40, src + (done + current) * ss, chunk * ss, 3)
        size = current * ds
        ea = dst + done * ds
        for part in (size & ~15, size & 8, size & 4):
            if part:
                yield (0x20, ea, part, 0)
                ea += part
        done += current
        current = min(count - done, chunk)

def fixture(h, ls, events):
    image = h["image"]
    fp, size, ss, ds, chunk, mode = SHAPES[image]
    if (h["fp_lo"] | h["fp_hi"] << 32) != fp or h["bin_size"] != size:
        raise ValueError("wrong fingerprint or size")
    if (h["flags"] or not h["completed"] or not h["halted"] or h["status"]
            or h["entry_pc"] or h["exit_pc"] != 0x3ff00
            or h["abi_flags"] != 3 or h["abi_tag"]
            or h["desc_size"] != 256 or h["desc_ls"] != 0x3fc00
            or h["ctx_ls"] != 0x3fbc0 or h["manager_iface"]
            or h["manager_slot"] or h["manager_entry"] != 0x3ff10):
        raise ValueError("unsupported completion or Context2 shape")
    d = ls[h["desc_ls"]:h["desc_ls"]+256]
    c = h["ctx_ls"]
    io = be32(ls, c)
    if (io != (size+1023)&~1023 or io+144 > len(ls)
            or be32(d, 0x14) != 144 or be32(d, 0x18) != 24576
            or int.from_bytes(d[10:12], "big") != 8
            or be32(d, 0x24) != (16 if image == 20489 else 8)
            or be32(d, 0x30) != 144 or be32(d, 0x38) != 288):
        raise ValueError("unsupported staged geometry")
    p = ls[io:io+144]
    src, dst, index_src, count = (be32(p, x) for x in (0x40, 0x44, 0x4c, 0x5c))
    if (be32(p, 0x64) != (ss << 16 | ds)
            or be32(p, 0x68) not in (mode << 24, mode << 24 | 0x10000)
            or not 0 < count <= 65536 or min(src, dst) < 0x10000
            or (src | dst) & 15 or index_src in (src, dst)):
        raise ValueError("unsupported vertex format")
    matrices = 1
    data = p[:64]
    if image == 20489:
        cache = be32(ls, c+8)
        n = be32(d, 0x40)
        if not n or n % 64 or n > 16384 or cache < io+144 or cache+n > c:
            raise ValueError("unsupported staged palette")
        matrices = n//64
        data = ls[cache:cache+n]
    transfers = [(code, ea, n, tag, payload)
                 for kind, _, code, _, _, ea, n, tag, payload in events if kind == 4]
    expected = list(schedule(src, dst, count, ss, ds, chunk))
    if len(transfers) <= len(expected) or transfers[len(expected)][:2] != (0x40, index_src):
        raise ValueError("no distinct secondary-index phase boundary")
    prefix = transfers[:len(expected)]
    if [t[:4] for t in prefix] != expected:
        raise ValueError("vertex DMA schedule mismatch")
    out = bytearray(struct.pack("<6I", image, src, dst, count, matrices, len(prefix)))
    words = struct.unpack(">"+"I"*(len(data)//4), data)
    out.extend(struct.pack("<"+"I"*len(words), *words))
    for op, ea, n, tag, payload in prefix:
        out.extend(struct.pack("<3I", op, ea, n))
        out.extend(payload)
    return count, len(prefix), len(transfers)-len(prefix), out

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("captures", type=Path)
    ap.add_argument("--image", type=int, choices=SHAPES, action="append")
    ap.add_argument("--schedule-only", action="store_true",
                    help="validate recorded DMA prefix geometry without compiling or comparing PUT bytes")
    ap.add_argument("--exe", type=Path, help="prebuilt replay_xrd_live_vertex executable")
    ap.add_argument("--sanitize", action="store_true")
    args = ap.parse_args()
    paths = sorted(args.captures.rglob("*.spcap")) if args.captures.is_dir() else [args.captures]
    selected = set(args.image or SHAPES)
    totals = Counter()
    hashes = Counter()
    failed = 0
    with tempfile.TemporaryDirectory(prefix="xrd-live-vertex-") as tmp:
        exe = args.exe.resolve() if args.exe else Path(tmp)/("replay.exe" if os.name == "nt" else "replay")
        if not args.schedule_only and not args.exe:
            cc = os.environ.get("CC", "clang")
            flags = ["-std=c11", "-O2", "-DSPU_SCALAR_HELPERS", "-I"+str(ROOT/"include"),
                     "-I"+str(ROOT/"runtime/spu")]
            if args.sanitize:
                flags += ["-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
            subprocess.run([cc, *flags, str(ROOT/"tests/replay_xrd_live_vertex.c"),
                            "-o", str(exe), "-lm"], check=True)
        for path in paths:
            try:
                h, _, ls, events = load(path)
                image = h["image"]
                if image not in selected:
                    continue
                count, prefix, suffix, payload = fixture(h, ls, events)
                hashes[image, hashlib.sha256(ls[:h["bin_size"]]).hexdigest()] += 1
                if not args.schedule_only:
                    r = subprocess.run([str(exe)], input=payload, capture_output=True, timeout=15)
                    if r.returncode:
                        raise ValueError(r.stderr.decode(errors="replace").strip() or "native replay failed")
                totals[image, "captures"] += 1
                totals[image, "vertices"] += count
                totals[image, "prefix DMA"] += prefix
                totals[image, "unmodeled suffix DMA"] += suffix
            except (ValueError, OSError, subprocess.TimeoutExpired) as e:
                print(f"{path.name}: {e}", file=sys.stderr)
                failed += 1
    for image in sorted(selected):
        print(image, ", ".join(f"{k}={totals[image,k]}" for k in
                               ("captures", "vertices", "prefix DMA", "unmodeled suffix DMA")))
        for (im, digest), n in sorted(hashes.items()):
            if im == image:
                print(f"  staged LS SHA256 {digest}: {n} (not raw image identity)")
    print(f"failed={failed}; " + ("DMA schedule only; no arithmetic test" if args.schedule_only
                                  else "native prefix compared byte-for-byte; suffix not executed"))
    return int(bool(failed) or any(not totals[image, "captures"] for image in selected))

if __name__ == "__main__":
    sys.exit(main())
