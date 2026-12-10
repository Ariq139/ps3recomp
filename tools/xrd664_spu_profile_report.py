#!/usr/bin/env python3
"""Combine observed SPU job, checkpoint and DMA-poll diagnostics for one run."""
import argparse
from collections import Counter, defaultdict
import json
import math
import re

PHASES = ("lookup", "reset", "stage", "execute", "teardown")
POLL_MODES = {0: "sleep", 1: "watch_without_notification", 2: "watch_notified"}


def summarize_log(lines):
    groups = defaultdict(Counter)
    patterns = {
        "jobprof": ("runs", "misses", "failed"),
        "jobphase": ("runs", *PHASES),
        "jobcpu": ("samples", "execute_wall", "execute_cpu"),
    }
    malformed = 0
    for line in lines:
        match = re.match(r"^\[(jobprof|jobphase|jobcpu)\] (.*)$", line.strip())
        if not match or "image=" not in match[2]:
            continue
        kind, fields = match[1], dict(re.findall(r"(\w+)=([^\s]+)", match[2]))
        try:
            image = int(fields["image"])
            fingerprint = f"{int(fields['fp'], 16):016X}"
            values = {}
            for key in patterns[kind]:
                value = fields[key]
                if key in ("runs", "misses", "failed", "samples"):
                    value = int(value)
                else:
                    if not value.endswith("ms"):
                        raise ValueError("expected milliseconds")
                    value = float(value[:-2])
                if not math.isfinite(value) or value < 0:
                    raise ValueError("negative or nonfinite metric")
                values[f"{kind}_{key}"] = value
        except (KeyError, ValueError, OverflowError):
            malformed += 1
            continue
        groups[image, fingerprint].update(values)
    rows = []
    for (image, fp), v in groups.items():
        row = {"image": image, "fingerprint": fp, **v}
        if v["jobphase_runs"]:
            row["mean_execute_ms"] = v["jobphase_execute"] / v["jobphase_runs"]
        if v["jobcpu_samples"]:
            row["sample_mean_cpu_ms"] = v["jobcpu_execute_cpu"] / v["jobcpu_samples"]
        if v["jobcpu_execute_wall"]:
            row["sample_cpu_wall_ratio"] = v["jobcpu_execute_cpu"] / v["jobcpu_execute_wall"]
        rows.append(row)
    return {"images": sorted(rows, key=lambda r: (-r.get("jobphase_execute", 0), r["image"], r["fingerprint"])),
            "malformed_records": malformed}


def summarize_trace(events, top=20):
    checkpoints = defaultdict(Counter)
    waits = defaultdict(Counter)
    phases = defaultdict(Counter)
    locks = defaultdict(Counter)
    malformed = 0
    for kind, who, a, b, lo, hi in events:
        if not math.isfinite(lo) or not math.isfinite(hi) or hi < lo:
            malformed += 1
            continue
        ms = (hi - lo) / 1000
        if kind == 45:
            if lo != hi or b < 0 or b >= 0x40000 or b & 3:
                malformed += 1
                continue
            checkpoints[a][b] += 1
        elif kind == 46:
            mode = POLL_MODES.get(b, "unknown")
            waits[a][mode + "_count"] += 1
            waits[a][mode + "_wall_ms"] += ms
        elif kind == 38 and 0 <= b < len(PHASES):
            phases[a][PHASES[b] + "_count"] += 1
            phases[a][PHASES[b] + "_wall_ms"] += ms
        elif kind == 37:
            locks[a]["mfc_lock_count"] += 1
            locks[a]["mfc_lock_wall_ms"] += ms
    rows = []
    for image in sorted(set(checkpoints) | set(waits) | set(phases) | set(locks)):
        pcs = checkpoints[image]
        rows.append({"image": image, "recorded_checkpoint_visits": sum(pcs.values()),
                     "top_checkpoints": [{"pc": hex(pc), "recorded_visits": n}
                                         for pc, n in sorted(pcs.items(), key=lambda x: (-x[1], x[0]))[:top]],
                     "job_phases": dict(phases[image]), "repeat_poll_waits": dict(waits[image]),
                     "mfc_locks": dict(locks[image])})
    return {"images": rows, "malformed_records": malformed}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--log", help="one process's stderr (periodic delta reports)")
    p.add_argument("--trace", help="one PS3_FTRACE text capture")
    p.add_argument("--top", type=int, default=20)
    args = p.parse_args()
    if not (args.log or args.trace) or args.top < 1:
        p.error("supply --log and/or --trace, with positive --top")
    report = {"limitations": "Checkpoint visits are not CPU samples or durations. Wall spans overlap; no causal frame path is inferred. Job CPU samples cover only profiled invocations. Log windows and trace windows may differ; do not sum them. A watch notification is not proof of a guest predicate becoming true. Capture loss and unreported tails can bias results."}
    if args.log:
        with open(args.log, encoding="utf-8", errors="replace") as f:
            report["log"] = summarize_log(f)
    if args.trace:
        from jq_trace_report import load
        from frame_latency_report import quality
        events, dropped = load(args.trace)
        report["trace"] = summarize_trace(events, args.top)
        report["trace"]["quality"] = quality(args.trace, events, dropped)
    print(json.dumps(report, indent=2, sort_keys=True, allow_nan=False))


if __name__ == "__main__":
    main()
