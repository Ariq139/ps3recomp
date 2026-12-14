#!/usr/bin/env python3
"""Compare observed D3D12 Present-return intervals with a frame budget.

Spans may overlap, and neither a Present return nor a guest flip proves
scanout. No causal critical path is inferred from overlapping timelines.
"""
import argparse
from collections import Counter, defaultdict
import json
import math

from jq_trace_report import load, stats
from frame_latency_report import quality, pair

CATEGORIES = {
    1: "ppu_syscall", 2: "ppu_usleep", 3: "spu_wait",
    4: "spu_busy_wall", 5: "rsx_acquire", 6: "rsx_acquire_gaveup",
    7: "fifo_drain", 10: "present_call", 12: "gpu_wait",
    15: "ppu_hle", 18: "jq_execute_wall", 20: "jq_snapshot_wait",
    29: "jq_prepare", 30: "jq_admit_wait", 32: "fifo_idle",
    37: "mfc_lock", 39: "reservation_lock", 42: "descriptor_alloc",
    43: "jq_sync_lock", 46: "spu_dma_poll_wait",
}
PHASES = ("lookup", "reset", "stage", "run", "teardown")


def merged(spans):
    out = []
    for lo, hi in sorted(spans):
        if hi <= lo:
            continue
        if out and lo <= out[-1][1]:
            out[-1] = (out[-1][0], max(hi, out[-1][1]))
        else:
            out.append((lo, hi))
    return out


def coverage(frames, spans):
    """Union coverage in disjoint, ordered frames, not sum of worker times."""
    spans = merged(spans)
    i, out = 0, []
    for lo, hi in frames:
        while i < len(spans) and spans[i][1] <= lo:
            i += 1
        j, total = i, 0.0
        while j < len(spans) and spans[j][0] < hi:
            a, b = spans[j]
            total += max(0.0, min(hi, b) - max(lo, a))
            if b > hi:
                break
            j += 1
        i = j
        out.append(total)
    return out


def summarize(events, target_fps=30.0):
    if not math.isfinite(target_fps) or target_fps <= 0:
        raise ValueError("target FPS must be finite and positive")
    budget = 1e6 / target_fps
    presents = sorted((e for e in events if e[0] == 10),
                      key=lambda e: (e[5], e[4], e[1]))
    results = defaultdict(list)
    counts = Counter()
    keys = Counter((e[1], e[5]) for e in presents)
    for e in events:
        if e[0] == 44:
            counts[f"{e[2]:08x}"] += 1
            if e[4] == e[5]:
                results[(e[1], e[5])].append(e)
    valid = []
    for e in presents:
        key = (e[1], e[5])
        matches = results[key]
        valid.append(keys[key] == 1 and len(matches) == 1 and matches[0][2] == 0)
    frames = []
    for i in range(1, len(presents)):
        a, b = presents[i-1], presents[i]
        # Do not bridge a failed/occluded/unmatched Present, a thread change
        # or overlapping calls. S_OK is not evidence of display scanout.
        if (valid[i-1] and valid[i] and a[1] == b[1] and
                a[5] <= b[4] and a[5] < b[5]):
            frames.append((a[5], b[5]))
    durations = [b-a for a,b in frames]
    late = [d > budget for d in durations]
    groups = defaultdict(list)
    images = defaultdict(float)
    for k, who, a, b, lo, hi in events:
        name = CATEGORIES.get(k)
        if k == 38 and 0 <= b < len(PHASES):
            name = "job_phase_" + PHASES[b]
            if b == 3:
                images[a] += hi-lo
        if k == 12:
            name = "gpu_wait_" + {0:"idle",1:"submission_slot",2:"backbuffer"}.get(a,"other")
            groups["gpu_wait"].append((lo, hi))
        if name:
            groups[name].append((lo, hi))
    overlaps = {}
    for name, spans in sorted(groups.items()):
        values = coverage(frames, spans)
        overlaps[name] = {
            "observed_union": stats(values),
            "late_intervals": stats([v for v, miss in zip(values, late) if miss]),
            "within_budget_intervals": stats([v for v, miss in zip(values, late) if not miss]),
        }
    return {
        "target_fps": target_fps, "budget_ms": budget/1000,
        "present_calls": len(presents), "matched_s_ok": sum(valid),
        "present_results": dict(counts),
        "intervals_excluded": max(0, len(presents)-1)-len(frames),
        "present_return_intervals": stats(durations), "over_budget": sum(late),
        "over_budget_fraction": sum(late)/len(late) if late else None,
        "observed_overlap": overlaps,
        "spu_run_wall_ms_by_image": [
            {"image": hex(i), "wall_ms": t/1000}
            for i,t in sorted(images.items(), key=lambda x: -x[1])
        ],
        "observed_edges": {
            "ref_queue_to_publish": pair(events,35,36,lambda e:e[1],lambda e:e[1],
                                         lambda a,b:a[2]==b[2]),
            "flip_request_to_done": pair([e for e in events if e[0]!=22 or e[3]==1],
                                         25,22,lambda e:e[2],lambda e:e[2]),
        },
        "limitations": (
            "Present-return intervals are not displayed-frame intervals. "
            "Trace loss or missing boundaries can bias results. Categories overlap "
            "and cannot be added; image wall time can exceed capture duration. "
            "No ready-time measurement, causal dependency graph, or FPS gain is proven."
        ),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", help="D3D12 PS3_FTRACE text capture")
    parser.add_argument("--target-fps", type=float, default=30.0)
    args = parser.parse_args()
    events, dropped = load(args.trace)
    report = summarize(events, args.target_fps)
    report["quality"] = quality(args.trace, events, dropped)
    print(json.dumps(report, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
