# XRD664 CPU contention and dependency scheduler

Low aggregate CPU usage does not establish that the game has CPU headroom
on its critical path. A single delayed PPU, SPURS JQ or FIFO thread can delay
a frame. CPU time, ready time, lock wait, cache/SMT contention and boost
frequency must be distinguished. This experiment does not replace the OS
scheduler, emulate guest timeslices, raise process priority, or run in real
time. Existing guest barriers, SPU0 leases, tag snapshots, queue capacity,
DMA ordering and synchronization predicates remain unchanged.

## One opt-in dependency scheduler

Set SPURS_JQ_SCHEDULER=DEPENDENCY before launch. It selects the existing
per-queue ready-head index, targeted completion wakeups, selective worker
wakeups, Windows worker/producer wake experiments and waiter priority,
plus a new bounded prefix preference. A head can be preferred if an actual
live, generation-matching completion waiter targets a queued node at most
32 positions into that head's queue list. Tag serials must be within the
waiter's captured watermark. Executing tasks and later admissions are not
prefix targets. No job is moved within a queue; only an already runnable
head can be selected. The existing oldest-dispatch credit allows one
preferred dispatch between oldest dispatches. This is a queue-local
heuristic, not an inferred cross-queue dependency graph or deadline proof.

Individual flags retain precedence, including SPURS_JQ_WAKE_OPT=0 and
explicit SPURS_JQ_DISPATCH_HEADS, SPURS_JQ_READY_HEADS, SPURS_JQ_WAIT_PRIORITY,
SPURS_JQ_DEPENDENCY_PREFIX, SPURS_JQ_TARGETED_WAKE, SPURS_JQ_SELECTIVE_WAKE,
SPURS_JQ_WORKER_WAKE and SPURS_JQ_PRODUCER_WAKE. Prefix preference requires
ready heads, waiter priority and targeted completion enabled. Test this
bundle versus its constituents; not every workload benefits from lookahead.
No worker-count default changes: compare SPURS_JQ_WORKERS=1 and 2.

## CPU accounting

Separate diagnostic runs:
- SPU_JOBPROF=5 SPU_JOBPHASE=1 SPU_JOBCPU_EVERY=64 samples one of every
  64 profiled invocations per thread. [jobcpu] reports actual sampled
  execute CPU and elapsed totals, sample count, fingerprint and image id.
  Use stride 1 to cover every image or vary the stride to detect periodic
  sampling bias. Existing [jobphase] totals still include all calls.
- SPURS_JQ_CPU_WINDOW_JOBS=1024 reports [host-cpu] wall/CPU deltas and
  completed jobs on each async worker. The window includes waits and
  cleanup; it is not an image-specific duration. No extra hot-path clock
  reads are added when the switches are off.
- Windows GetThreadTimes is quantized; small per-job deltas can be zero or
  exceed the matching elapsed interval. Compare long aggregated windows,
  not individual ratios. Missing clock readings are omitted. Do not
  interpret elapsed-minus-CPU as scheduler ready time: it includes sleeps,
  lock/IO waits and idle periods. Use Windows Performance Recorder CPU Usage
  (Precise) to identify context switches, ready delays and wait stacks.
  Correlate with existing PS3_FTRACE job admit/exec/complete and frame
  spans, preferably on separate runs if tracing changes behavior.

## Explicit Windows thread policy

Each role accepts PS3_HOST_<ROLE>_MASK (decimal or 0x hex affinity bitmask)
and PS3_HOST_<ROLE>_PRIORITY=above. Roles MAIN (boot PPU), PPU (other PPU
threads), JQ (async job workers), SPU (async SPU tasks), RSX (XRD664 FIFO
frame thread). Numbered JQ overrides, e.g. PS3_HOST_JQ0_MASK, precede
common JQ settings. Unset or empty means retain the inherited OS policy.
The implementation never demotes higher existing priorities or selects
TIME_CRITICAL, and does not change the audio mixer's existing policy.
Masks must be nonzero subsets of process affinity on single-group systems;
failure is logged and no fallback mask is invented. Multi-group systems
reject the affinity option. Inspect physical core/SMT/efficiency topology
with the host's tools before pinning. Do not assume even/odd logical CPUs
are separate physical cores, and do not automatically reserve a core.
Start with unpinned baseline; compare MAIN/RSX/JQ separated onto actual
physical cores only if traces justify it. Affinity can reduce scheduler
flexibility and turbo headroom and make performance worse.

## Host lock experiment

SPU_HOST_BLOCKING_LOCKS=1 replaces the yield-retry acquisition of the
taskset directory lock and cold missing-image deduplication lock with
the existing platform SRW lock abstraction. The same critical sections,
TLS recursion-avoidance state, and lock ordering are retained. Disabled
uses the original path. No changes to guest-visible busy waits, SPU
module polling or timer intervals: those need specific wake predicates.
The taskset lock is held over potentially expensive task-launch work;
measure actual contention before claiming a benefit.

## Controlled benchmark

Use the same binary, exact save/scene, renderer, worker count and clocks.
Compare default vs scheduler bundle, blocking locks alone, priority alone,
topology-aware affinity alone, and combined only after each passes.
Repeat idle and reproducible moderate background load at matched work rates.
Keep profiles and trace instrumentation off for the primary FPS runs;
collect separate diagnostics. Report median/p95/p99 frame times, audio
underruns, image 20489 execution wall/CPU per sampled job, worker CPU
windows, ready delays and job queue residence. Measure the background
workload's throughput too: raising priority can transfer latency to other
applications without making the runtime more efficient.
Use original ordering/tag/barrier/lease/wake and taskset tests plus
tools/test_host_contention_policy.py and tools/test_spu_job_phases.py.
Keep experimental defaults off pending Windows integration and matched
gameplay results. No speedup is claimed. No raw traces, captures, or
generated title files belong in this PR.
