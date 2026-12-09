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
common JQ settings. With OS mode, unset or empty means retain the inherited
OS policy. An explicitly supplied mask (including empty) overrides automatic
placement hints.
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

## Automatic host placement and renderer worker budget (Windows)

- `PS3_HOST_SCHEDULER=OS` is the default; no automatic ideal-processor hints.
- `PS3_HOST_SCHEDULER=BALANCED` uses an eligible CPU-set topology snapshot,
  physical-core and SMT occupancy, relative efficiency class and LLC grouping.
  It gives critical threads soft placement hints; it never pins them or
  replaces the Windows scheduler. Manual role masks retain precedence.
- `PS3_HOST_SCHEDULER=ADAPTIVE` additionally samples per-CPU busy time through
  dynamically loaded PDH counters every two seconds. At most one hint is
  changed per sample, with a six-second cooldown per role and a minimum
  100-point score improvement. Missing samples invalidate feedback rather
  than implying idle CPUs. This is a heuristic, not a ready-time measurement.
  Unsupported topology/counters fall back to OS or static placement.
  The topology is a startup snapshot; parked or unavailable CPU sets are
  excluded and multi-group systems are not automatically placed.
- `PS3_HOST_WORKER_BUDGET=AUTO` reserves configured JQ capacity plus two
  critical host threads and one physical core of headroom. A numeric 0..64
  explicitly limits extra optional renderer workers; unset is unlimited.
  ADAPTIVE reduces the available budget at 75% and 90% system CPU utilization.
  Mandatory JQ/PPU/SPU work is never gated. Only additional vertex/shader
  workers compete for these tokens; display and other system threads are not
  counted. An unavailable token falls back to serial required work or skips
  speculative work. Budget reservations do not guarantee exclusive CPU cores.
- `RSX_VERTEX_DYNAMIC_CHUNKS=1` lets the owner and awake vertex helpers claim
  chunks from a shared cursor. The owner does not wait for workers that never
  joined. ADAPTIVE enables this unless explicitly disabled. Each batch still
  joins participating workers before guest state and output can be reused.
  This is intra-draw load sharing, not general cross-draw vertex pipelining.

## Async renderer experiments (Windows)

`RSX_D3D12_FP_ASYNC_PREWARM=1` overlaps compilation of owned immutable HLSL
with draw preparation using a budgeted, below-normal worker. On-demand
compilation can claim unstarted work instead of waiting behind it. Only the
renderer publishes shader results and updates the disk cache. A denied
budget skips speculative compilation even if parallel prewarm is also set.

`RSX_D3D12_ASYNC_PRESENT=1` is an experimental XRD664-runner-only handoff.
The renderer records to independent scanout textures; a separate DIRECT
queue copies the completed texture to the current swapchain backbuffer and
presents it. Explicit queue fences protect source reuse. There is one
outstanding mailbox entry and no intentional frame dropping. The FIFO owner
retains the original guest flip completion call after the host Present
returns, not merely after enqueue. While pending, lookahead stops before
another flip marker, a direct API flip, subchannel-7 or uncertain incrementing
method packets; recovery/recycle is deferred. This is a bounded prototype,
not a proof of all guest flip/timing interactions. Existing direct-API and
other completion paths require Windows gameplay validation. Other backend
entry points retain synchronous return behavior. The feature rejects adaptive
flip pacing, fake GET and alternate renderer modes; unsupported setup uses
legacy targets where possible. If display thread creation fails, scanout
remains synchronous. Extra GPU copy, texture memory and queue waits can
outweigh the overlap. Do not enable in a release preset before validation.

Suggested testing order (one switch at a time, same workload): dependency
scheduler, BALANCED, ADAPTIVE, AUTO budget, dynamic chunks, async shader
prewarm, async presentation, then combined. Keep an OS-mode control. Test
non-default worker counts, CPU masks, budget=0, shutdown, minimize/restore,
window resize, device removal, flip ordering, FIFO recovery, and image
correctness under the D3D12 debug layer. Compare actual Present intervals,
not just guest flip rate. Compare CPU usage per physical core, PPU/JQ/RSX
ready time and background application throughput. Do not infer improvement
from more uniform CPU charts alone.

Portable policy fixtures `tools/test_host_balance_policy.py` and
`tools/test_gcm_async_present_gate.py` cover topology scoring, masks, SMT,
hysteresis, budget math and conservative packet gating. Exact fixture/header
blobs were compiled and passed with Clang C17 and C++17, ASan and UBSan on
Linux. Full Windows build, PDH/CPU-set integration, async resource lifetimes,
worker wake behavior and matched game performance are not validated here.
Generic asynchronous guest DMA and cross-draw vertex pipelines are deferred:
those require dependency and guest memory lifetime proofs beyond this PR.


## Further 30 FPS critical-path experiments

These changes remain independently opt-in, except for cache-line padding of
already-enabled coherence shards and resource-lock selection inside the
explicit dependency scheduler. No guest timing, barrier, REF value order,
or reservation semantics are deliberately changed.

| Switch | Scope |
| --- | --- |
| Existing ADAPTIVE scheduler | Sample worker CPU activity over the existing monitor window. Idle optional workers lose placement weight. Cap optional capacity by spare eligible physical cores as well as average utilization; any busy SMT sibling or critical-role hint excludes that core. Existing tokens are not revoked. Soft hints and CPU time are not processor residency or ready time. |
| SPURS_JQ_WAIT_BOOST=1 | Above-normal priority donation only to executing asynchronous JQ jobs matching a live targeted ID/tag waiter and queue generation. Restore prior priority after the job or waiter exit. Manual JQ priority overrides win. Does not implement arbitrary cross-queue or cross-subsystem inheritance. |
| SPURS_JQ_SCHEDULER=DEPENDENCY | Also selects the existing separate JQ resource lock, unless explicitly overridden with SPURS_JQ_RESOURCE_LOCK. |
| GCM_REF_POLL_HINT=1 | Skip futile REF publication-lock attempts before the known due time. Reset the hint on enqueue. Retain the original 200 us minimum and authoritative checks; do not infer observation of a value by a guest waiter. |
| PS3_USLEEP_CACHE_TIMERS=1 | Per-FLS reusable sleep timer handles with cleanup and fallback to the original path. This is not conversion of guest memory polling into events. |
| RSX_D3D12_FP_PERSISTENT_POOL=1 | Bounded eight-slot immutable shader compile queue, one persistent below-normal worker, optional-worker budget. Only render owner publishes cache results. Never join speculative work during a frame; demanded running work can be compiled redundantly by the ordinary path. Uses existing prewarm eligibility guards. |
| RSX_D3D12_TEX_UPLOAD_RING=1 | Lazy 64 MiB mapped texture staging ring, 512-byte alignment, real submission-fence retirement. Try cached completion first, poll only on allocation pressure; fall back without waiting. The allocator/backbuffer/frame-slot fences still apply. |
| RSX_RAW_COALESCE_QUADS=1 | With existing raw coalescing, combine contiguous complete indexed non-flat quad lists within a packet; every original word must contain whole quads. Preserve feedback, query, restart and capacity guards. Cross-packet pair optimization remains triangle-only. |
| PS3RECOMP_XRD664_LOCK_SHARDS | Existing sharding now places independent shard lock words on separate 64-byte cache lines. Same hash, domain and lock acquisition. |
| P5_PPU_PGO=GENERATE or USE | CMake opt-in for title-generated PPU source using matched GCC or GNU-style Clang C/C++ drivers. Retain original floating-point/ISA flags. For USE set P5_PPU_PGO_PROFILE to the GCC directory or merged Clang profdata. If combined with SPU PGO use the same mode and profile path. Default OFF. |

Offline comparison: python tools/xrd664_deadline_report.py trace.txt
--target-fps 30 reports observed successful D3D12 Present-return intervals,
p50/p95/p99 and the fraction over 33.33 ms. It rejects ambiguous result
pairs and does not bridge failed, occluded or unmatched presents. It
compares union-of-spans overlap for late and within-budget intervals, and
lists observed REF/flip edges and accumulated SPU image execution wall
time. The report does not infer scanout, CPU ready delays, complete trace
coverage, or a causal critical path. Categories overlap; never sum them
to obtain total frame time.

Use a clean baseline and enable one switch at a time. Compare identical
scenes with and without the same background workload, resolution and
presentation mode; retain actual output, audio, flip ordering, job/DMA
state, and frame latency. Capture only locally; do not commit game images
or trace dumps.

Still gated by evidence: shortening REF's 200 us compatibility interval
needs complete consumer-observation proof; event conversion requires
verified polling predicates and producer coverage; independent GPU command
recording and GPU SPU compute need immutable work and bit-exact replay
evidence. General cross-subsystem live dependency scheduling and whole
submission-slot replacement are not implemented. The separately stacked
SPU kernel PRs are not merged into this branch or activated. Full Windows
compilation, D3D12 integration, guest correctness and matched gameplay
benchmarks remain required.

### Persistent compiler follow-up

With RSX_D3D12_FP_PERSISTENT_POOL=1, an exact source already in the
persistent pool skips the speculative source copy and disk-cache probe.
The renderer uses a nonblocking shared-lock lookup; a miss or a busy lock
retains the original prepass path. A budget-denied worker packet is detached
under the pool lock and disposed outside it, making the source eligible for
future prewarm instead of retaining an empty READY slot. Offers scan for
duplicates once. The pool remains bounded; eviction, pressure and timing
may still cause an ordinary demand compile. No speculative worker join or
cache publication by a worker is introduced.

Validation (Linux, 2026-12-09):
- Original deadline report: all four unittest cases passed. The report,
  fixture and both imported modules matched their Git blob SHAs at
  194cf7b24997e851a5628d01982b31bd8e4a714d.
- Production pool header and new POSIX threaded fixture
  tests/test_rsx_fp_compile_pool.c: Clang C17, -O1 -g -pthread -Wall
  -Wextra -Werror -Wno-missing-field-initializers -fsanitize=address,undefined.
  PASS: 100 denial/retry cycles, exact ready transfer, demand during
  running/queued work, duplicate ownership with an earlier free slot, and
  unused blob disposal at shutdown. Windows APIs and D3DCompile are mocked.
- The backend capture-site integration was reviewed in source only. Full
  checkout still fails DNS resolution; no native Windows build, D3D12
  execution, trace or FPS benchmark was performed.

For the next Windows A/B, keep the same shader-cache state and scene,
toggle only the persistent pool, and record shader compile counts, disk
cache probes, Present-return intervals and guest/audio correctness. Do
not infer a speedup from the fixture.

### Follow-up: avoid idle speculation and scheduler rescans

Four independent launch-time experiments; defaults are unchanged.

| Switch | Scope |
| --- | --- |
| SPURS_JQ_PREFIX_CACHE=1 | With ready-head waiter-priority scheduling, cache the ID/tag-prefix match as a per-queue bit. Invalidate on enqueue, take, waiter registration/unlink and queue-generation advance. Both head-only and 32-node prefix limits retain the original match. The pool lock still protects all state; the live runnable predicate and oldest-dispatch fairness remain authoritative. |
| SPURS_JQ_READY_WAKE=1 | With the ready-head index enabled, suppress worker notifications if no head is ready. Shutdown bypasses the filter; without ready heads the original notification path remains. Completion and producer notifications, SPU0 lease checks and baton passing are unchanged. |
| RSX_D3D12_FP_PREWARM_BACKOFF=1 | Requires the persistent shader pool and its existing prepass guards. Empty capture passes skip 1, 2, 4, 8, 16, then at most 32 subsequent prepasses. A nonempty capture or demand bytecode miss resets the delay, even if the miss finds a ready or disk-cached result. No change to demand compilation, cache identity or guest draw execution. An empty capture is a heuristic, not proof that future frames have no new shaders. |
| RSX_D3D12_EMPTY_RETIRE_SKIP=1 | Skip the completion query in non-forced retirement collection when the resource list is empty. Nonempty lists and shutdown retain original collection. Signal failures and actual waits still check errors; cached completion may be older and device removal may be detected later than with the unconditional query. No fence or lifetime rule is relaxed. |

Validation (Linux, 2026-12-09): Clang C17 -O2 -g -Wall -Wextra
-Werror -fsanitize=address,undefined, tests/test_xrd664_followup_policy.c:
3,200,000 cached/reference comparisons across 50,000 randomized queue/waiter
mutations and both prefix limits, all 16 ready-wake truth-table combinations,
and exponential cooldown, cap and reset tests passed. The original prefix
header, both new headers and fixture were hash-verified. The test uses
modeled queue/waiter records; it does not exercise the native scheduler's
invalidation call sites, OS wakeups or D3D12. Those changes were reviewed
against the source at the previous head. Git checkout still fails DNS.
No Windows build, gameplay, native GPU correctness or FPS measurement.

Run a paired Windows trial with the existing dependency scheduler and
persistent pool enabled, each new switch isolated. Compare existing JQ
wait/dispatch traces, prewarm lookup/hash/time counters, audio holes, and
Present-return frame intervals. Exercise barrier blocking, queue reuse,
synchronous CopyPush fallback and shutdown before enabling wake filtering
for normal gameplay. For retirement, test device loss and resource
replacement with a live D3D12 debug layer. The ordered resource-retirement
queue, additional display allocators and shared-image header recycling
remain deferred pending lifetime/integration checks.
