#!/usr/bin/env python3
"""Observed JQ latency from PS3_FTRACE; not a proof of the critical path."""
import argparse
from bisect import bisect_left, bisect_right
import collections
import json
import math
import re

ADMIT, SERIAL, EXEC, IMAGE, SYNC, TARGET = range(16, 22)
COMPLETE, FLAGS = 26, 27


def load(path):
    header, events = '', []
    with open(path, encoding='utf-8') as f:
        for line in f:
            if line.startswith('# ps3_ftrace '):
                header = line.strip()
            elif line.strip() and not line.startswith(('#', 'T ')):
                k, who, a, b, start, end = line.split()
                event = (int(k), int(who), int(a, 16), int(b, 16), float(start), float(end))
                if not all(math.isfinite(t) for t in event[4:]) or event[4] > event[5]:
                    raise ValueError('negative span')
                events.append(event)
    match = re.search(r'\bdropped=(\d+)\b', header)
    return events, int(match[1]) if match else None


def stats(values):
    values = sorted(values)
    if not values:
        return {'count': 0}
    return {'count': len(values), **{f'p{p}_ms': values[math.ceil(len(values)*p/100)-1]/1000
                                      for p in (50, 95, 99)}, 'max_ms': values[-1]/1000}


def analyze(events, dropped):
    jobs = collections.defaultdict(lambda: collections.defaultdict(list))
    images, syncs, targets = collections.defaultdict(list), [], collections.defaultdict(list)
    for e in events:
        k, who, a, b, start, end = e
        if k in (ADMIT, SERIAL, COMPLETE, FLAGS):
            jobs[who, a][k].append(e)
        elif k == EXEC:
            jobs[a, b][k].append(e)
        elif k == IMAGE:
            images[who].append(e)
        elif k == SYNC:
            syncs.append(e)
        elif k == TARGET:
            targets[who, a//32].append(e)
    def index(groups):
        return {key: (sorted(rows, key=lambda e: e[4]), sorted(e[4] for e in rows))
                for key, rows in groups.items()}

    def within(groups, key, start, end):
        rows, times = groups.get(key, ([], []))
        return rows[bisect_left(times, start):bisect_right(times, end)]

    images, targets = index(images), index(targets)
    matched, excluded = [], 0
    per_queue = collections.defaultdict(lambda: collections.defaultdict(list))
    for (q, jid), records in jobs.items():
        if any(len(records[k]) != 1 for k in (ADMIT, EXEC, COMPLETE)) or any(len(v) > 1 for v in records.values()):
            excluded += 1
            continue
        a, x, c = (records[k][0] for k in (ADMIT, EXEC, COMPLETE))
        if not a[4] <= x[4] <= x[5] <= c[4]:
            excluded += 1
            continue
        row = {'queue': q, 'job': jid, 'tag': a[3], 'host_tid': x[1],
               'admit_us': a[4], 'start_us': x[4], 'end_us': x[5], 'complete_us': c[4],
               'status': c[3], 'serial_low32': records[SERIAL][0][3] if records[SERIAL] else None,
               'flags': records[FLAGS][0][3] if records[FLAGS] else None}
        inside = within(images, x[1], x[4], x[5]) if x[1] else []
        row['image'] = inside[0][2] if len(inside) == 1 else None
        matched.append(row)
        for name, duration in [('queue_delay', x[4]-a[4]), ('execution_wall', x[5]-x[4]),
                               ('publication_delay', c[4]-x[5])]:
            per_queue[q][name].append(duration)
    # Do not infer a complete wait population from a low-32-bit tag serial,
    # reused queue slot, dropped event, or an already-running boundary job.
    # These are observed matching snapshot TARGET records, not dependency edges.
    sync_rows = collections.defaultdict(list)
    target_counts = collections.Counter()
    for _, tid, q, mask, start, end in syncs:
        sync_rows[q].append(end-start)
        hits = [t for t in within(targets, (tid, q), start, end) if mask & (1 << (t[2]%32))] if tid else []
        target_counts['observed'] += len(hits)
        if len({t[2] for t in hits}) != len(hits):
            target_counts['ambiguous_syncs'] += 1
    return {'dropped': dropped, 'complete_job_records': len(matched), 'excluded_job_keys': excluded,
            'capture_population_complete': False,
            'queues': {str(q): {k: stats(v) for k, v in metrics.items()} for q, metrics in per_queue.items()},
            'sync_wall': {str(q): stats(v) for q, v in sync_rows.items()},
            'target_records': dict(target_counts),
            'jobs': sorted(matched, key=lambda j: (j['admit_us'], j['queue'], j['job'])),
            'limitations': 'Observed complete tuples only. Queue lifetimes and serial epochs are not recorded; no exclusive critical-path attribution. Wall times can overlap. A dropped or boundary-truncated trace cannot establish complete coverage.'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace')
    args = parser.parse_args()
    print(json.dumps(analyze(*load(args.trace)), indent=2, sort_keys=True))


if __name__ == '__main__':
    main()
