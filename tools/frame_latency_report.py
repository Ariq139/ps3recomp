#!/usr/bin/env python3
"""Observed timeline edges and phase costs; never a reconstructed critical path."""
import argparse
import collections
import json
import re

from jq_trace_report import load, stats, analyze

def quality(path, events, dropped):
    header = footer = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("# ps3_ftrace "):
                header = dict(re.findall(r"(\w+)=([\d.]+)", line))
            elif line.startswith("# ps3_ftrace_end "):
                footer = dict(re.findall(r"(\w+)=([\d.]+)", line))
    expected = int(header["spans"]) if "spans" in header else None
    unpublished = int(footer["unpublished"]) if "unpublished" in footer else None
    written = int(footer["written"]) if "written" in footer else None
    final_dropped = int(footer["dropped"]) if "dropped" in footer else None
    return {"records": len(events), "expected": expected, "written": written,
            "dropped": dropped, "final_dropped": final_dropped, "unpublished": unpublished,
            "record_count_consistent": expected == written == len(events),
            "no_record_loss_detected": expected == written == len(events) and
                dropped == final_dropped == unpublished == 0,
            "capture_population_complete": False}

def pair(events, first, last, key_first, key_last, accept=lambda x,y: True):
    a, b = collections.defaultdict(list), collections.defaultdict(list)
    for e in events:
        if e[0] == first:
            a[key_first(e)].append(e)
        elif e[0] == last:
            b[key_last(e)].append(e)
    durations, ambiguous = [], 0
    for key in a.keys() | b.keys():
        if len(a[key]) != 1 or len(b[key]) != 1:
            ambiguous += 1
            continue
        x, y = a[key][0], b[key][0]
        if x[5] > y[4] or not accept(x,y):
            ambiguous += 1
            continue
        durations.append(y[5] - x[5])
    return {"observed": stats(durations), "unmatched_or_ambiguous_keys": ambiguous}

def summarize(events, backend):
    refs = pair(events, 35, 36, lambda e:e[1], lambda e:e[1],
                lambda x,y:x[2]==y[2])
    # DONE without publication is not a completed guest flip.
    flips = pair([e for e in events if e[0]!=22 or e[3]==1],
                 25, 22, lambda e:e[2], lambda e:e[2])
    phases, locks, admission, idle = (collections.defaultdict(list) for _ in range(4))
    phase_names = ["lookup", "reset", "stage", "run", "teardown"]
    for k,who,a,b,t0,t1 in events:
        if k == 38 and b < len(phase_names):
            phases[f"image {a:#x} {phase_names[b]}"].append(t1-t0)
        elif k == 37:
            locks[f"MFC image {a:#x} reason {b}"].append(t1-t0)
        elif k == 39:
            locks["reservation"].append(t1-t0)
        elif k in (29,30,42,43):
            admission[f"queue {a} kind {k}"].append(t1-t0)
        elif k == 32:
            idle[f"result {a:#x}"].append(t1-t0)
    def aggregate(groups):
        return {k:stats(v) for k,v in sorted(groups.items())}
    result = {"ref_queue_to_publish": refs, "flip_request_to_done": flips,
              "job_phase_wall": aggregate(phases), "lock_acquisition_wall": aggregate(locks),
              "admission_wall": aggregate(admission), "fifo_idle_wall": aggregate(idle),
              "ppu_put_stores": sum(e[0]==31 for e in events),
              "spu_dma_over_put": sum(e[0]==40 for e in events),
              "queue_lifetime_events": sum(e[0]==41 for e in events)}
    if backend == "d3d12":
        # Wait records carry only low32 target; do not join if a fence epoch
        # could be ambiguous. Multiple waits for one fence are legitimate.
        signals = collections.defaultdict(list)
        for e in events:
            if e[0] == 23:
                signals[e[2]].append(e)
        ages, waits, excluded = collections.defaultdict(list), collections.defaultdict(list), 0
        for e in events:
            if e[0] != 12:
                continue
            reason = {0:"idle",1:"submission_slot",2:"backbuffer"}.get(e[2],"other")
            waits[reason].append(e[5]-e[4])
            s = signals[e[3]]
            if len(s)!=1 or s[0][3]!=0 or s[0][5]>e[4]:
                excluded += 1
                continue
            ages[reason].append(e[5]-s[0][5])
        result.update(fence_wait_wall=aggregate(waits), signal_to_wait_return=aggregate(ages),
                      unmatched_fence_waits=excluded,
                      present_results=dict(collections.Counter(f"{e[2]:08x}" for e in events if e[0]==44)))
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("trace")
    p.add_argument("--backend", choices=("d3d12","metal","unknown"), default="unknown")
    args=p.parse_args()
    events,dropped=load(args.trace)
    result=summarize(events,args.backend)
    result["quality"]=quality(args.trace,events,dropped)
    jq=analyze(events,dropped)
    result["jq_observed_complete_tuples"]=jq["complete_job_records"]
    result["jq_excluded_job_keys"]=jq["excluded_job_keys"]
    result["limitations"]="Observed pairs only; overlapping spans, missing boundaries, sequence wrap and trace perturbation preclude critical-path or scanout claims."
    print(json.dumps(result, indent=2, sort_keys=True))

if __name__=="__main__":
    main()
