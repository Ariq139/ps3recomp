#!/usr/bin/env python3
"""Inspect bounded SPURCAP1 runtime job snapshots (no guest code execution)."""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import struct
import sys

HEADER = struct.Struct('<8s38I')
EVENT = struct.Struct('<10I')
FIELDS = ('version header length flags image fp_lo fp_hi bin_size job_ea desc_size '
          'desc_ls ctx_ls worker abi_flags abi_tag manager_iface manager_slot manager_entry '
          'ls_size gpr_words entry_pc events completed halted exit_pc status stop mbox intr '
          'pending begin_seq end_seq spu_id stall reservation mbox_valid mbox_cmd reserved').split()
FLAG_NAMES = {1: 'truncated', 2: 'nonplain-command', 4: 'missing-transfer',
              8: 'transfer-mismatch', 16: 'nested-job', 32: 'outstanding'}
MAX_BYTES = 8 * 1024 * 1024


def load(path):
    """Return metadata, register bytes, LS bytes and ordered events; reject bad framing."""
    with Path(path).open('rb') as f:
        raw = f.read(MAX_BYTES + 1)
    if not HEADER.size <= len(raw) <= MAX_BYTES:
        raise ValueError('file length outside capture bounds')
    magic, *words = HEADER.unpack_from(raw)
    h = dict(zip(FIELDS, words))
    if (magic != b'SPURCAP1' or h['version'] != 1 or h['header'] != HEADER.size
            or h['length'] != len(raw) or h['ls_size'] != 262144 or h['gpr_words'] != 512
            or h['reserved'] or h['flags'] & ~63 or h['completed'] not in (0, 1)
            or h['halted'] not in (0, 1) or not h['begin_seq'] < h['end_seq']
            or not 0 < h['bin_size'] <= h['ls_size']
            or not 0 < h['desc_size'] <= 1024 or h['desc_ls'] + h['desc_size'] > h['ls_size']
            or h['ctx_ls'] + 48 > h['ls_size']):
        raise ValueError('invalid header')
    pos = HEADER.size + 4 * h['gpr_words']
    regs = raw[HEADER.size:pos]
    ls = raw[pos:pos+h['ls_size']]
    pos += h['ls_size']
    if pos > len(raw) or h['events'] > (len(raw) - pos) // EVENT.size:
        raise ValueError('truncated initial state or impossible event count')
    events = []
    pending = None
    invalid = False
    for _ in range(h['events']):
        if pos + EVENT.size > len(raw):
            raise ValueError('truncated event header')
        kind, pc, code, val, lsa, lo, hi, size, tag, n = EVENT.unpack_from(raw, pos)
        pos += EVENT.size
        if pos + n > len(raw) or kind not in (1, 2, 3, 4):
            raise ValueError('invalid event framing')
        ea = lo | hi << 32
        if kind == 4:
            if not 0 < size == n <= 16384 or lsa + n > len(ls) or tag >= 32:
                raise ValueError('invalid transfer payload')
            if pending != (code, lsa, ea, size, tag):
                invalid = True
            pending = None
        else:
            if n or code >= 128:
                raise ValueError('invalid channel event')
            if kind == 1 and code == 21:
                if pending is not None or val not in (0x20, 0x40):
                    invalid = True
                pending = (val, lsa, ea, size, tag) if val in (0x20, 0x40) else None
        events.append((kind, pc, code, val, lsa, ea, size, tag, raw[pos:pos+n]))
        pos += n
    if pos != len(raw):
        raise ValueError('extra bytes after events')
    if not h['flags'] and (invalid or pending is not None or h['pending'] or h['stall'] or h['reservation']):
        raise ValueError('unflagged incomplete/nonplain DMA sequence')
    return h, regs, ls, events


def be32(b, offset):
    return int.from_bytes(b[offset:offset+4], 'big')


def variant(h, ls):
    # Geometry first: the two stride words are hypotheses for these exact
    # images, not an interpretation of arbitrary SPU job parameter blocks.
    d = ls[h['desc_ls']:h['desc_ls']+h['desc_size']]
    if len(d) < 48:
        return 'short descriptor'
    c = h['ctx_ls']
    io = be32(ls, c)
    desc = ('desc=%d io=%d out=%d in-list=%d cache-list=%d' %
            (len(d), be32(d, 0x14), be32(d, 0x18),
             int.from_bytes(d[0x0a:0x0c], 'big'), be32(d, 0x24)))
    fp = h['fp_lo'] | h['fp_hi'] << 32
    if fp in (0xA96F7BFCEB376D57, 0x6E7DE3E6FC4F280F, 0x3459B0866D6A73E2) and io+0x70 <= len(ls) and be32(d, 0x14) >= 0x70:
        desc += (' selector=%d count=%d words54/60/64=%08X/%08X/%08X' %
                 (be32(ls, c+0x24), be32(ls, io+0x5c), be32(ls, io+0x54),
                  be32(ls, io+0x60), be32(ls, io+0x64)))
    return desc


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('paths', nargs='+', type=Path)
    args = ap.parse_args()
    paths = sorted({p for root in args.paths for p in (root.rglob('*.spcap') if root.is_dir() else [root])})
    groups = defaultdict(Counter)
    variants = defaultdict(Counter)
    failures = 0
    for path in paths:
        try:
            h, _, ls, events = load(path)
        except (OSError, ValueError) as e:
            print(f'{path}: {e}', file=sys.stderr)
            failures += 1
            continue
        key = (h['image'], h['fp_lo'] | h['fp_hi'] << 32)
        g = groups[key]
        g['files'] += 1
        g['clean completed'] += int(not h['flags'] and h['completed'])
        g['failed jobs'] += int(not h['completed'])
        for bit, name in FLAG_NAMES.items():
            g[name] += bool(h['flags'] & bit)
        for kind, _, code, _, _, _, size, _, payload in events:
            if kind == 4:
                g['transfer bytes'] += len(payload)
                g['GETs' if code == 0x40 else 'PUTs' if code == 0x20 else 'other transfers'] += 1
        variants[key][variant(h, ls)] += 1
    for key, g in sorted(groups.items()):
        print(f'image={key[0]} fingerprint={key[1]:016X}: ' + ', '.join(f'{k}={v}' for k, v in g.items() if v))
        for v, n in variants[key].most_common(12):
            print(f'  {n:5d} {v}')
    print(f'files={len(paths)} malformed={failures}; clean completed means framing/ordinary DMA only, not native equivalence')
    return int(failures != 0 or not paths)


if __name__ == '__main__':
    sys.exit(main())
