#!/usr/bin/env python3
"""Observed flip/present timeline from PS3_FTRACE, not a causal frame join."""
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
import json
import math
import re

SYSCALL, FLIP_FIFO, FLIP_REQ, PRESENT, FLIP_DONE, FLIP_SEQ_REQ = 1, 8, 9, 10, 22, 25
EVENT_QUEUE_RECEIVE = 130
KINDS = {SYSCALL, FLIP_FIFO, FLIP_REQ, PRESENT, FLIP_DONE, FLIP_SEQ_REQ}
HEADER = re.compile(r'# ps3_ftrace start_us=(\S+) end_us=(\S+) spans=(\d+) dropped=(\d+)')


def load(path):
    header, rows, count = None, [], 0
    first, last = None, None
    with open(path, encoding='utf-8') as f:
        for line_no, line in enumerate(f, 1):
            line = line.strip()
            if line.startswith('# ps3_ftrace '):
                m = HEADER.fullmatch(line)
                if not m or header is not None:
                    raise ValueError(f'line {line_no}: invalid or duplicate header')
                start, end = map(float, m.group(1, 2))
                if not math.isfinite(start) or not math.isfinite(end) or start >= end:
                    raise ValueError('invalid nominal capture window')
                header = dict(start_us=start, end_us=end, spans=int(m[3]), dropped=int(m[4]))
            elif line and not line.startswith(('#', 'T ')):
                k, who, a, b, t0, t1 = line.split()
                k, who, a, b = int(k), int(who), int(a, 16), int(b, 16)
                t0, t1 = float(t0), float(t1)
                if not math.isfinite(t0) or not math.isfinite(t1) or t0 > t1:
                    raise ValueError(f'line {line_no}: invalid span')
                count += 1
                first = t0 if first is None else min(first, t0)
                last = t1 if last is None else max(last, t1)
                if k in KINDS and (k != SYSCALL or a == EVENT_QUEUE_RECEIVE):
                    rows.append((k, who, a, b, t0, t1, line_no))
    if header is None or count > header['spans']:
        raise ValueError('missing header or inconsistent span count')
    header['first_record_begin_us'] = first
    header['last_record_end_us'] = last
    header['parsed_spans'] = count
    header['unaccounted_slots'] = header['spans'] - count
    return header, rows


def analyze(header, rows, ppu_tid=None, min_wait_ms=0, receive_lr=None):
    start, end = header['start_us'], header['end_us']
    kinds = defaultdict(list)
    for r in sorted(rows, key=lambda e: (e[4], e[5], e[6])):
        kinds[r[0]].append(r)
    seqs, requests, fifo, presents = (kinds[k] for k in (FLIP_SEQ_REQ, FLIP_REQ, FLIP_FIFO, PRESENT))
    legacy_by_key, seq_by_key = defaultdict(list), defaultdict(list)
    # gcm_flip_request emits both records with the same clock reading and buffer.
    # The timestamp is rounded in the dump; multiple records at that key are ambiguous.
    for r in requests:
        legacy_by_key[r[4], r[2]].append(r)
    for r in seqs:
        seq_by_key[r[4], r[3]].append(r)
    serial_counts = Counter(r[2] for r in seqs)
    request_rows, used = [], set()
    for r in seqs:
        key = r[4], r[3]
        legacy = legacy_by_key[key]
        pair = len(legacy) == len(seq_by_key[key]) == 1
        l = legacy[0] if pair else None
        if l:
            used.add(l[6])
        request_rows.append(dict(sequence_low32=r[2], sequence_repeated=serial_counts[r[2]] > 1,
                                 request_us=r[4], host_tid=r[1] or None, buffer=r[3],
                                 sequence_line=r[6], request_line=l[6] if l else None,
                                 in_fifo=bool(l[3]) if l else None,
                                 pair_status='unique_observed_pair' if pair else
                                 ('ambiguous' if legacy else 'missing_legacy'),
                                 producer_guest_tid=None, fifo_line=None, request_to_fifo_ms=None))
    unpaired_requests = [dict(line=r[6], request_us=r[4], buffer=r[2], in_fifo=bool(r[3]))
                         for r in requests if r[6] not in used]
    fifo_times = [r[4] for r in fifo]
    present_times = [r[4] for r in presents]
    request_times = [r[4] for r in requests]

    def lines_between(records, times, lo, hi):
        return [r[6] for r in records[bisect_left(times, lo):bisect_left(times, hi)]]

    presentation_rows = []
    for i, r in enumerate(presents):
        prev = present_times[i-1] if i else None
        # A descriptive time bin, not a consumed flip set. Tied starts cannot
        # be ordered by timestamps; leave the bin and interval unknown.
        ordered = prev is not None and prev < r[4] and (i+1 == len(presents) or presents[i+1][4] > r[4])
        presentation_rows.append(dict(present_id=r[6], present_begin_us=r[4], present_end_us=r[5],
                                      host_tid=r[1] or None, boundary_clipped=r[4] < start or r[5] > end,
                                      interval_from_previous_present_ms=(r[4]-prev)/1000 if ordered else None,
                                      fifo_lines_since_previous_start=lines_between(fifo, fifo_times, prev, r[4]) if ordered else None,
                                      associated_flip_sequences=None, associated_wake_id=None,
                                      associated_request_us=None, associated_fifo_us=None, associated_submission_id=None,
                                      request_to_fifo_ms=None, fifo_to_present_ms=None,
                                      observed_pipeline_starvation_ms=None))
    wait_rows = []
    positive = [r for r in presents if r[4] < r[5]]
    positive_starts = [r[4] for r in positive]
    positive_ends = sorted(r[5] for r in positive)
    instant_times = [r[4] for r in presents if r[4] == r[5]]
    for r in kinds[SYSCALL]:
        if ((ppu_tid is not None and r[1] != ppu_tid) or
                (receive_lr is not None and r[3] != receive_lr) or r[5]-r[4] < min_wait_ms*1000):
            continue
        lo, hi = max(start, r[4]), min(end, r[5])
        if lo >= hi:
            continue
        j = bisect_right(request_times, r[5])
        candidate = request_times[j] if r[5] < end and j < len(request_times) and request_times[j] < end else None
        candidates = ([e[6] for e in requests[j:bisect_right(request_times, candidate)]]
                      if candidate is not None else [])
        overlaps = (bisect_left(positive_starts, hi)-bisect_right(positive_ends, lo)
                    + bisect_left(instant_times, hi)-bisect_left(instant_times, lo))
        wait_rows.append(dict(wake_id=r[6], guest_tid=r[1], guest_lr=r[3], receive_begin_us=r[4],
                              receive_end_us=r[5], boundary_clipped=(lo != r[4] or hi != r[5]),
                              presents_started_during_wait=bisect_left(present_times, hi)-bisect_left(present_times, lo),
                              presents_overlapping_wait=overlaps,
                              fifo_lines_during_wait=lines_between(fifo, fifo_times, lo, hi),
                              requests_during_wait=bisect_left(request_times, hi)-bisect_left(request_times, lo),
                              next_request_candidate_us=candidate, next_request_candidate_lines=candidates,
                              next_request_status=('observed_candidate' if candidate is not None else
                                                   'return_outside_window' if r[5] >= end else 'not_observed_before_end'),
                              requests_at_return=bisect_right(request_times, r[5])-bisect_left(request_times, r[5]) if r[5] < end else None,
                              pending_flips_at_receive_begin=None, pending_flips_at_receive_end=None,
                              sync_begin_us=None, sync_end_us=None, target_tag_serial=None, target_image=None,
                              target_admission_us=None, target_dispatch_us=None, target_completion_us=None,
                              event_push_us=None, dependent_put_us=None, dependent_flip_sequence=None,
                              matched_flip_fifo_us=None, matched_present_us=None, linkage_confidence='unresolved'))

    windows = [('capture', start, end)]
    for name, seconds, tail in [('first_10s', 10, False), ('last_10s', 10, True), ('last_5s', 5, True)]:
        length = seconds*1e6
        if end-start >= length:
            windows.append((name, end-length if tail else start, end if tail else start+length))
    phases = []
    for name, lo, hi in windows:
        n = bisect_left(present_times, hi)-bisect_left(present_times, lo)
        returns = [w for w in wait_rows if lo <= w['receive_end_us'] < hi]
        phases.append(dict(window=name, start_us=lo, end_us=hi, present_calls=n,
                           selected_receive_returns=len(returns),
                           returns_with_overlapping_present=sum(w['presents_overlapping_wait'] > 0 for w in returns),
                           presents_per_nominal_second=n*1e6/(hi-lo),
                           flip_requests=bisect_left(request_times, hi)-bisect_left(request_times, lo),
                           fifo_markers=bisect_left(fifo_times, hi)-bisect_left(fifo_times, lo)))
    return dict(capture=header, capture_population_complete=False, selected_ppu_tid=ppu_tid,
                selected_receive_lr=receive_lr, min_wait_ms=min_wait_ms, phases=phases, requests=request_rows,
                unpaired_legacy_requests=unpaired_requests,
                fifo=[dict(line=r[6], fifo_us=r[4], buffer=r[2], sequence_low32=None, fifo_position=None) for r in fifo],
                flip_done=[dict(line=r[6], tick_us=r[4], sequence_low32=r[2], published=bool(r[3])) for r in kinds[FLIP_DONE]],
                presentations=presentation_rows, receive_waits=wait_rows,
                limitations=[
                    'FLIP_REQ and FLIP_SEQ_REQ share a clock reading and buffer; unique observed pairs are not proof against missing records or sequence wrap.',
                    'FLIP_FIFO has no request sequence or FIFO position. Raw FIFO words can create requests during execution; direct requests need not have a FIFO marker.',
                    'PRESENT has no consumed flip identity; time bins are not associations. Calls can fail or coalesce and do not establish physical display.',
                    'Receive spans are observed syscall durations, not matched event deliveries or necessarily successful wakeups. Producer identity, JQ dependency and FIFO readiness are not recorded here.',
                    'Counts are observed; nominal header bounds can extend past early process exit. Missing records and boundary work preclude complete population, backlog or starvation claims.',
                ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace')
    parser.add_argument('--ppu-tid', type=int, help='guest PPU tid; omit for all receive spans')
    parser.add_argument('--min-wait-ms', type=float, default=0)
    parser.add_argument('--receive-lr', type=lambda s: int(s, 0), help='guest receive LR (e.g. 0x1234)')
    args = parser.parse_args()
    if not math.isfinite(args.min_wait_ms) or args.min_wait_ms < 0:
        parser.error('--min-wait-ms must be finite and nonnegative')
    print(json.dumps(analyze(*load(args.trace), args.ppu_tid, args.min_wait_ms, args.receive_lr), indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
