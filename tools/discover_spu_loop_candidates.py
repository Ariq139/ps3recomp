#!/usr/bin/env python3
"""Rank capture-only SPU loop candidates by measured guest-PC sample counts.

Input: one lifted TU and CSV with columns pc,samples (PC is decimal or 0x hex).
Supply its exact SHA256 and runtime image ID; the caller must attribute the
samples to that same image/source revision. No native code is enabled here.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import re

from outline_spu_loop import mask, outline
from spu_kernel_replay import extract

FUNCTION = re.compile(r'\bvoid\s+([A-Za-z_]\w*)\s*\(spu_context\s*\*\s*ctx\)\s*\{')
LABEL = re.compile(r'loc_([0-9A-F]{8}):')
ENTRY = re.compile(r'goto\s+loc_([0-9A-F]{8});')
BACK = re.compile(r'if\s*\([^;{}]+\)\s*goto\s+loc_([0-9A-F]{8});')


def read_samples(path):
    counts = {}
    with path.open(newline='', encoding='utf-8') as f:
        for row in csv.DictReader(f):
            pc, n = int(row['pc'], 0), int(row['samples'])
            if not 0 <= pc < 0x40000 or pc & 3 or n < 0:
                raise ValueError('invalid aligned local-store PC or sample count')
            counts[pc] = counts.get(pc, 0) + n
    if not any(counts.values()):
        raise ValueError('no measured samples')
    return counts


def discover(data, samples):
    source = data.decode('utf-8', 'surrogateescape').replace('\r\n', '\n')
    candidates = []
    seen = set()
    # Enumerate generated definitions, then use the production outliner as
    # the authority. The cheap line scan is only a candidate generator.
    for fn in FUNCTION.findall(mask(source)):
        if fn in seen:
            continue
        seen.add(fn)
        body, _ = extract(source, fn, validate=False)
        lines = [line.strip() for line in mask(body).splitlines()]
        labels = {}
        for i, line in enumerate(lines):
            label = LABEL.fullmatch(line)
            if label:
                labels.setdefault(int(label[1], 16), []).append(i)
        for i, line in enumerate(lines):
            back = BACK.fullmatch(line)
            if not back:
                continue
            start = int(back[1], 16)
            positions = labels.get(start, [])
            if len(positions) != 1 or positions[0] >= i:
                continue
            begin = positions[0]
            prefix = [x for x in lines[:begin] if x]
            entry_match = ENTRY.fullmatch(prefix[-1]) if prefix else None
            # The outliner validates both canonical skipped-entry and
            # natural head-entry loops, including every external edge.
            entry = int(entry_match[1], 16) if entry_match else start
            pc = start
            for instruction in lines[begin:i+1]:
                if not instruction:
                    continue
                label = LABEL.fullmatch(instruction)
                if label:
                    if int(label[1], 16) != pc:
                        break
                else:
                    pc += 4
            else:
                exit_pc = pc
                if not start <= entry < exit_pc <= 0x40000:
                    continue
                weight = sum(samples.get(p, 0) for p in range(start, exit_pc, 4))
                if not weight:
                    continue
                try:
                    _, info = outline(data, fn, start, entry, exit_pc, 'CAPTURE')
                except ValueError:
                    continue
                candidates.append(dict(info, samples=weight))
    return sorted(candidates, key=lambda c: (-c['samples'], c['function'], c['start']))


def main():
    p = argparse.ArgumentParser(__doc__)
    p.add_argument('--source', type=Path, required=True)
    p.add_argument('--source-sha256', required=True)
    p.add_argument('--image-id', type=lambda s: int(s, 0), required=True)
    p.add_argument('--samples', type=Path, required=True)
    args = p.parse_args()
    try:
        if not 0 <= args.image_id <= 0xFFFFFFFF:
            raise ValueError('invalid runtime image ID')
        data = args.source.read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        if digest != args.source_sha256.lower():
            raise ValueError('source SHA256 mismatch')
        samples = read_samples(args.samples)
        candidates = discover(data, samples)
    except (OSError, ValueError, KeyError) as e:
        p.error(str(e))
    print(json.dumps(dict(mode='CAPTURE_ONLY', source=str(args.source),
                          source_sha256=digest, image_id=args.image_id,
                          total_samples=sum(samples.values()), candidates=candidates),
                     indent=2))


if __name__ == '__main__':
    main()
