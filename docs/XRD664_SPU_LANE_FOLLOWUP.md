# XRD664 SPU lane follow-up: reuse, contention and native attribution

Base: master at `a7a26477c2091699714f8813a7fa57f288de6144`. PR #62 is already merged.
The December 10 thread-attribution report places active host PCs in image
20489 (A96F7BFCEB376D57) and image 20483. Five passive stack snapshots
do not measure per-image CPU shares. The 13.73 FPS capture is a baseline,
not a matched benchmark for this branch.

## Scope

Keep the direct lifted-job architecture. The separate resident SPURS policy
scheduler already has persistent per-instance lanes; JQ host workers already
persist, but each job must start with its required architectural register,
local-store and DMA state. Do not substitute resident policy contexts for
independent JQ job contexts or change the guest-visible SPU number.

| Area | Implementation / activation |
| --- | --- |
| Host worker attribution | Name JQ threads `spu jq N` once on entry (Windows; the existing POSIX name helper is a no-op). This is a host diagnostic name only. |
| Persistent host storage | Successful existing `SPU_JOB_RESET_WRITE_WATCH=1` resets no longer build a second unused overwritten-range reset plan. The original range/tail/full reset path still runs on write-watch failure. This is not persistence of guest LS contents. |
| Contention | `SPURS_JQ_HEADER_MAILBOX=1` additionally requires `SPURS_JQ_WORKER_MAILBOX=1` and `SPURS_JQ_ALLOC_RECYCLE=1`. A dedicated exact-header mailbox per worker handles shared-image jobs after descriptor and image retirement. Image refcounts still retire under the original resource lock. A busy mailbox retains the combined locked recycler; shutdown drains mailboxes after joining workers. |
| Reservation teardown | `SPU_JOB_SKIP_EMPTY_COH_UNREGISTER=1` additionally requires `SPU_MFC_PRIVATE_ENGINE=1` and the existing private job LS guard. Skip the registry lock only for a private-engine job with no listed holder, slot, index line, live count or valid reservation. PC-sampled or any listed/ambiguous context retains locked unregister. |
| Watch contention | Remove a watch and report membership in one bucket traversal under the existing lock. Only actual removal decrements the global sharding exclusion count. The DMA poll callback wakes once per armed flag, not once per repeated producer write. Timeout, registration, normal retry, and guest completion predicates are unchanged. |
| Native register code | Generation-time `PS3RECOMP_SPU_CFG_ENTRY_LIVENESS=1` with existing `PS3RECOMP_SPU_CFG_REGIONS=1` omits old-value loads only for registers definitely overwritten before first read in the unconditional first-entry prefix of an already validated closed integer loop. All written registers still commit. No FP, LS, interrupt or external-entry guard is relaxed. Requires re-lifting. |
| Guest checkpoint attribution | Generation-time `PS3RECOMP_SPU_BLOCK_TRACE=1` inserts diagnostic calls at function entries, internal branch targets, merged entries after interrupt checks, and instruction gaps. Each record carries the canonical lifted PC and image ID, not a native sampled PC. Runtime `SPU_BLOCK_TRACE_EVERY` defaults to 64 per TU/thread; 1 records every checkpoint within the trace window (may fill it). Requires PS3_FTRACE and re-lifting. Calls inhibit some register-region/leaf optimization; do not benchmark diagnostic generated code. |
| Repeated-DMA waits | `SPU_DMA_POLL_TRACE=1` with PS3_FTRACE records time spent in the existing one-ms backoff path, distinguishing Sleep, watch without a notification, and watch notified. The existing `SPU_DMA_POLL_WAKE=1` range checks decide whether to arm a watch. No watchdog limit, polling predicate, or producer notification coverage is changed. |

The switches above do not enable the separate captured geometry loop
experiments. Use the existing source-pinned replay/outline workflow for image
20489, and discover candidates for 20483 only from its exact source and
attributed observations. No title-specific generated files, captures, or
native SPU patch PRs are merged by this change.

## Capture and analysis

Use a fresh build of the same title and exact original EBOOT, and record all
effective flags, compiler, ISA, binary/source hashes and worker count.
Separate diagnostics from baseline/optimized gameplay runs.

For the normal native build, set SPU_JOBPROF=5, SPU_JOBPHASE=1,
SPU_JOBCPU_EVERY=64 (or 1 for every profiled invocation),
SPURS_JQ_CPU_WINDOW_JOBS=1024, SPU_DMA_POLL_TRACE=1 and a PS3_FTRACE
window that starts after reaching the same battle scene. Enable existing
PS3_FTRACE_LOCKS only for a separate high-frequency lock diagnostic.
Use SPU_DMA_REPEAT_LOG for repeat-episode image/PC/EA attribution.

Analyze one process log and one trace (their windows may differ):

```sh
python tools/xrd664_spu_profile_report.py --log run.stderr.txt --trace trace.txt
python tools/xrd664_deadline_report.py trace.txt --target-fps 30
```

The new report aggregates periodic job CPU and phase deltas by image and
fingerprint; trace aggregates are separate by image. It also ranks recorded
checkpoint visits and splits repeat wait outcomes. Check record loss and
unpublished spans. A deterministic checkpoint stride may alias periodic
loops; compare multiple strides and use true time-weighted native sampling
for CPU ranking. Never feed checkpoint visit counts into a tool expecting
measured CPU samples without explicitly changing the metric. A notification
is not proof of a changed guest predicate, and overlapping wall spans are
not exclusive time or a causal critical path.

## Validation performed

Linux isolated tests (Clang C17 -O2 -g -Wall -Wextra -Werror,
AddressSanitizer and UndefinedBehaviorSanitizer):
- tests/test_xrd664_spu_followup.c (-pthread): 50,000 mailbox ownership
  transfers with two consumer threads; 100,000 randomized watch membership
  and callback-order operations (indexed and global); 256 private-cleanup
  predicate combinations.
- tests/test_xrd664_spu_trace_hooks.c: mocked notification before and during
  park, duplicate wake suppression, sleep/no-notification/notification trace
  modes, disabled trace clock reads, checkpoint stride, and range guards.
- Python unittest: five tests covering 50,000 randomized liveness prefixes,
  read-before-write rejection, periodic job deltas, image/fingerprint
  grouping, malformed input, checkpoint visits, phase/lock/poll aggregation.

The exact new/updated helper and fixture blob hashes match the isolated
test copies. The generator integration fixture in tools/test_register_regions.py
was added but not executed against the full generator. Production call sites
and generator integration are source-reviewed only. Git clone/ls-remote fails
DNS resolution in this container. Native Windows compilation, real JQ
shutdown/descriptor/image ownership, reset parity, real reservation/wake
behavior, generated-source replay, and gameplay/FPS remain unverified.

## Next validation gates

1. Run existing JQ integration and scheduler tests, including same-queue
   service, copy async, ordering, SPU0 lease and queue shutdown; exercise the
   header mailbox under image eviction and shutdown.
2. Run existing job-context/write-watch/reset tests and compare all GPR/LS
   state, DMA writes, exit and guest-visible completion before enabling the
   reset and empty-unregister experiments.
3. Run existing lockline, coherency, DMA repeat and SPU event tests on Windows
   and POSIX; inspect notification and reservation semantics under contention.
4. Run the complete lifter/register-region fixtures and differential native
   replay. For 20489/20483, verify source, image, selected ISA and actual
   activation. Native register allocation beyond validated regions, true
   periodic CPU sampling and arbitrary wait-loop replacement remain gated.
5. Benchmark one switch at a time against the same scene and workload.
   Compare per-image CPU/phase costs, JQ ready/dispatch/retirement costs,
   audio, guest output, p50/p95/p99 frame intervals and actual FPS. Do not
   change worker count or the 200 us REF compatibility interval based on
   passive stack snapshots.

## Follow-up: priority-query overhead and per-image profiling

- `SPURS_JQ_LAZY_BOOST=1`, with existing `SPURS_JQ_WAIT_BOOST=1`,
  defers GetThreadPriority until an executing job first has a registered
  target waiter requiring donation. Untargeted jobs do not query the OS.
  The base is captured at the first donation attempt rather than dispatch
  in lazy mode; all boosts/restores for that job use that saved base.
  Existing above-normal priority, explicit priority overrides (including
  empty), failed OS operations and restore retry/disable behavior are
  retained. A failed restore never becomes a new base priority. Explicit
  priority presence is now cached per worker; launch settings must remain
  immutable. The worker and handle still live under the pool lock.
- `SPU_JOBCPU_PER_IMAGE=1`, with existing job/phase profiling and
  `SPU_JOBCPU_EVERY`, gives each host thread independent sampling phases
  for up to 64 registered image IDs. Distinct colliding IDs retain separate
  counters. On overflow new IDs share a fallback stride; stride 1 still
  samples every profiled invocation. This avoids cross-image aliasing in
  common alternating-image schedules but is not random or time-weighted
  sampling; periodic behavior within an image can still alias. Windows
  CPU-time quantization and incomplete profiling windows still apply.
- DMA repeat watchdog configuration is initialized and cached in the
  existing thread-local repeat state instead of unsynchronized mutable
  shared statics. Default values (256 repeats, 30 s, 2 ms yield window)
  and explicitly supplied numeric values, including zero, retain their
  existing interpretation. The repeat matching keys, per-thread episode
  lifetime, watchdog and guest transfer policy are not changed. Launch
  settings are assumed immutable.

### Follow-up validation

The previous outstanding static register-region fixture now passes in
isolation: exact Git blobs e380a1dcd44eb9f8714421c2b9d2c7b7d25eec8e,
4d4caac409e2d6917e689068b5dcf00f21c1774f and
689c36f953753c50154e1de127194fd380bfbe4c. The five previous Python
unittests also passed again. This is not full lifter/title integration.

New portable tests, Clang C17 -O2 -g -Wall -Wextra -Werror with ASan/UBSan:
- tests/test_xrd664_spu_priority_sampling.c: mocked priority APIs;
  100,000 untargeted lazy jobs issued zero get/set calls. Mid-job donation,
  repeated target transitions, high priority, failed reads/sets and
  restore failure/disable/recovery tested. In a synthetic sequence of
  128,000 alternating jobs (image 20489/20483, stride 64), the old stride
  recorded 2,000/0 samples; per-image stride recorded 1,000/1,000.
  Also tested all 64 slots, collisions, overflow, disabled/every-job modes.
- tests/test_spu_dma_repeat_config.c (-pthread): six concurrent workers
  each exercise default, override and zero settings in separate joined
  runs, for 180,000 cached reads total.
Exact test/header hashes checked against GitHub blobs. Native production
call sites reviewed in source only. Full Git checkout still fails DNS,
and native Windows build, OS priority behavior, DMA integration, gameplay
and measured performance remain unverified. No FPS gain inferred from
synthetic results.


## Follow-up: exact 128-bit AVX2 integer-to-single conversion

The Dec 10 native stack/disassembly report contains AVX shuffles, blends and
conversions in the hot lifted SPU images. This motivates testing a narrower
conversion path; it does not establish that CSFLT/CUFLT dominate either image.

`-DPS3RECOMP_XRD664_AVX2_INT_TO_FLOAT=ON` (default OFF, independent of the
consolidated XRD profile) selects the new helper for existing AVX2 TUs.
It does not force an ISA or change non-AVX2/scalar/ARM paths. Rebuild the
native title; no re-lift is needed for ordinary calls to these helpers.

Instead of converting all four original integers to doubles, select either
the upper 24 bits or the original low-byte value (for a magnitude below
256). Conversion of that selected value to float is exact regardless of
MXCSR rounding. Its exponent recovers the highest set bit; a variable
integer shift of the original unsigned magnitude produces the truncated
fraction. The signed path uses PABSD's unsigned magnitude, including
INT_MIN. Constant RI8 scales outside the saturation/underflow boundaries
allow the compiler to remove the corresponding checks. Exponent 255 remains
a normal extended-range SPU binade; zero and underflow remain positive
zero. The previous implementation remains available when the switch is off.

### Isolated validation (Linux, Dec 10)

Clang 17 C17 -O2 -mavx2 -Wall -Wextra -Werror with ASan/UBSan:
4,726,784 lane comparisons passed against an independent integer reference
and a copy of the previous double-width AVX2 path. All 256 scales, all four
MXCSR rounding modes, signed/unsigned extrema, powers of two and adjacent
values, and randomized magnitudes included. Exact helper and test blobs
verified. This is an isolated helper test, not a generated-title replay.

Reproducible commands on an AVX2-capable POSIX host:

```sh
clang -std=c17 -O2 -mavx2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test_spu_avx2_int_to_float.c -o /tmp/test_cxflt
/tmp/test_cxflt
clang -std=c17 -O3 -mavx2 tests/bench_spu_avx2_int_to_float.c -o /tmp/bench_cxflt
/tmp/bench_cxflt
```

Synthetic microbenchmark on virtualized AMD EPYC 9V74, Clang 17, pinned
to one logical CPU, 1,024 resident random input vectors, 18,000 passes
per timed call, scale 155, alternating old/new measurement order across
seven pairs. Final run medians (ns per four-lane vector, including loop
and accumulation overhead):

| Helper | Previous | Experimental | Time reduction |
| --- | ---: | ---: | ---: |
| CSFLT | 2.326 | 1.719 | 26.1% |
| CUFLT | 2.416 | 1.522 | 37.0% |

Both implementations produced matching accumulated results. This is a
host microbenchmark, not a game speedup, and varies with processor,
compiler, operand distribution, scale, register pressure and surrounding
code. Full checkout remains unavailable (GitHub DNS resolution failure).
CMake/production wrapper integration source-reviewed only; no native
Windows build, differential title replay, image activation or FPS result.
Run the existing full SPU float-estimate/exact tests with the switch enabled
and disabled on the target CPU before recommending the experiment for
normal gameplay.


## Follow-up: extended straight-line GPR regions and SSE2 comparisons

Both experiments default off and are independent.

- Build-time `-DPS3RECOMP_XRD664_SSE_FLOAT_COMPARE=ON` uses a narrower
  integer SIMD implementation for FCEQ, FCGT, FCMEQ and FCMGT in existing
  SSE2-capable non-scalar translation units. No ISA flag is forced.
  Rebuild; no re-lift is required for ordinary helper calls. A magnitude
  comparison with 0x007fffff identifies every exponent-zero encoding.
  Equality compares canonicalized original bits (or magnitudes);
  signed ordering complements the magnitude bits only on negative
  operands, keeping their sign. This preserves all comparison masks,
  including exponent 255 as a normal extended-range value. No host
  floating arithmetic or rounding-state changes.
- Generation-time `PS3RECOMP_SPU_EXTRA_REGIONS=1` with
  `PS3RECOMP_PROMOTE_SPU_GPRS=1` (or existing float-region promotion)
  admits 18 further exact by-value helpers into the straight-line pass:
  dynamic SHUFB, immediate compares, selected word/halfword/quad shifts
  and rotates, and the four bitwise SPU single comparisons. The original
  decoded provenance, exact helper name, operand spelling and register
  bounds remain required. Re-lift using a clean generated output.
  PC discontinuities now materialize locals in the extended mode,
  even without an emitted label. All written GPRs are still committed.
  Specialized constant/guarded SHUFB macros, conversion instructions
  (including forms that may halt), context/memory/channel/trace effects
  and unknown text remain barriers. Closed CFG, leaf inlining, LS
  forwarding and MFC passes retain their previous whitelists. This may
  expose more native register reuse and common shuffle-mask decoding
  to the compiler; the dynamic SHUFB helper itself is not replaced.
  There is no measured whole-image register-promotion speedup.

### Validation (Linux, December 10)

- Clang 17 C17 -O2 -Wall -Wextra -Werror -UNDEBUG with ASan/UBSan:
  tests/test_spu_sse_float_compare.c passed 7,394,304 lane comparisons
  per build (SSE2-only `-msse2 -mno-avx`, and `-mavx2`).
  Compared all four operations with an independent scalar reference and
  copies of the previous SIMD operations. Exhausted pairs of sign and
  exponent values with selected fraction patterns, plus 200,000 mixed
  randomized vectors. Not exhaustive over all fraction pairs.
- Existing tools/test_register_regions.py and both
  tools/test_spu_cfg_entry_loads.py unittests passed. Two new
  tools/test_spu_extra_regions.py tests passed, including 20,000
  randomized register-dataflow sequences with aliases, variable region
  length and gaps. Abstract pure functions test substitution and
  materialization, not individual instruction semantics. New shape tests
  cover dynamic shuffle/compare chains and rejected barrier cases.
- Exact tested helper, generator pass, fixtures and benchmark blob hashes
  verified. Production wrapper, CMake test registration and lifter
  integration are source-reviewed only. No actual generated-image replay.

Synthetic microbenchmark (virtualized AMD EPYC 9V74, pinned logical
CPU 0, Clang 17 -O3 -mavx2, 1,024 resident vector pairs, 12,000 passes
per timed call, seven alternating-order pairs). Inputs include equal,
opposite-sign and independent random lanes. Medians in ns per four-lane
comparison, including loop/accumulation overhead:

| Operation | Previous | Experimental | Time reduction |
| --- | ---: | ---: | ---: |
| FCEQ | 1.198 | 0.585 | 51.2% |
| FCGT | 1.221 | 1.084 | 11.2% |
| FCMEQ | 0.746 | 0.580 | 22.3% |
| FCMGT | 0.813 | 0.568 | 30.1% |

All benchmark accumulators matched; individual timing pairs vary with
host scheduling. Reproduce on the target CPU using:

```sh
clang -std=c17 -O2 -msse2 -mno-avx -UNDEBUG -fsanitize=address,undefined tests/test_spu_sse_float_compare.c -o /tmp/test_cmp
/tmp/test_cmp
clang -std=c17 -O3 -mavx2 -UNDEBUG tests/bench_spu_sse_float_compare.c -o /tmp/bench_cmp
/tmp/bench_cmp
python tools/test_spu_extra_regions.py
```

Full checkout still fails GitHub DNS. No Windows build, CTest campaign,
lifter/title integration, same-scene image activation, audio or FPS
benchmark. Per-image timing is still needed to determine the frame
impact of these experiments. Do not infer a title speedup from helper
benchmarks.


## Follow-up: consolidated flags and byte-mask tables (Dec 10)

The XRD profile now includes the previously independent CSFLT/CUFLT and
float comparison experiments plus the new variable-count byte-mask
experiment. The earlier individual activation instructions remain valid
as overrides; their default-OFF statements apply to an XRD-OFF build.
See [XRD build profile](XRD664_BUILD_PROFILE.md) for exact build/runtime/
generation precedence and independent switches. Nine runtime lane defaults
include the direct prerequisites for header recycling, lazy priority
donation, empty private coherence teardown and the existing Windows
write-watch reset. No worker-count, dependency-scheduler, renderer,
diagnostic or title-loop switch is implicitly selected.

### Archive evidence (not a dynamic profile)

User-supplied XRD664-SPU-images-and-lifts-20261210.zip: verified all 95
listed SHA-256 checksums, 23 registered job lifts and 17 present raw job
images. All 17 raw lengths and legacy FNV-1a fingerprints match their
manifest entries. Six raw images are absent; the 23 lifts are existing
source, not newly generated or replayed. No archive files are committed.

Counted direct spu_* helper calls in the 23 job C lifts (excludes the
separate ELF lift). 15,855 SHUFB calls, 3,285 with identical source
registers; the existing dynamic SHUFB path is retained. The six variable
quadword byte operations below account for 9,492 static call sites:

| Image | ROTQBY | ROTQBYBI | SHLQBY | SHLQBYBI | ROTQMBY | ROTQMBYBI | Total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 20483 / 6E7DE3E6FC4F280F | 99 | 0 | 83 | 0 | 192 | 0 | 374 |
| 20489 / A96F7BFCEB376D57 | 101 | 0 | 84 | 0 | 194 | 0 | 379 |
| All 23 job lifts | 6840 | 2 | 817 | 0 | 1833 | 0 | 9492 |

The earlier passive stacks attribute execution to the 0x40 functions
of both images and 0x910 of 20489. The archive's matching named functions
contain 135, 104 and 4 of these call sites respectively. The prior
running executable was a dirty local build; matching image fingerprints
and function names do not establish identical emitted native code or
that these operations account for any measured fraction of execution.

### Implementation and validation

The new SPU_X86_BYTE_MASKS implementation (individual CMake override
PS3RECOMP_XRD664_X86_BYTE_MASKS) predecodes the 16 rotate and 32 left/right
shift counts into 1,280 bytes of read-only shuffle controls, potentially
duplicated across translation units. Each register-count operation uses
one indexed mask load and PSHUFB rather than broadcast, adjust, clamp,
endian conversion and shuffle. Zero padding, count masking, BI forms
and unsigned negated count semantics are preserved. The existing immediate
helpers and scalar/ARM paths are unchanged. No ISA flag is forced and
no re-lift is required for these six helpers. The data-load dependency and
table cache footprint may offset the improvement on other CPUs or in
different surrounding code.

Linux Clang 17 C17 -O2 with ASan/UBSan, SSE4.1-only and AVX2 builds:
2,240,000 vector comparisons (35,840,000 output bytes) passed per build
against both the copied previous SIMD mask calculation and an independent
scalar byte-index reference. Every effective count, random high bits and
the BI/negated count mappings tested. Production wrapper integration is
source-reviewed, not full-title-compiled.

Pinned virtual AMD EPYC 9V74 logical CPU 0, Clang 17 -O3 -mavx2,
1,024 resident random vectors and counts, 15,000 passes per timed call,
seven alternating-order pairs; median ns/vector including accumulation
and loop overhead:

| Operation | Previous | New | Time reduction |
| --- | ---: | ---: | ---: |
| Rotate | 0.463 | 0.431 | 6.9% |
| Left shift | 0.809 | 0.406 | 49.8% |
| Right shift | 0.945 | 0.458 | 51.5% |

Reproduce on a suitable x86 host:
```sh
clang -std=c17 -O2 -msse4.1 -mno-avx -UNDEBUG -fsanitize=address,undefined tests/test_spu_x86_byte_masks.c -o /tmp/test_masks
/tmp/test_masks
clang -O3 -mavx2 tests/bench_spu_x86_byte_masks.c -o /tmp/bench_masks
/tmp/bench_masks
python tools/test_spu_xrd_flags.py
python tools/test_xrd_lane_cmake.py
```

The exact runtime resolver and CMake policy base hashes were checked before
editing. New runtime policy fixture passed under ASan/UBSan with the
compiled XRD macro at both 0 and 1; 100 generation precedence combinations
and diagnostic isolation passed; real CMake configure/reconfigure fixture
passed six configurations (profile, legacy, override, removal and
disable). Exact tested helper/policy/fixture blobs checked. CMake target
wiring, runtime call sites, lifter and fresh pipeline provenance changes
are source-reviewed only. Git ls-remote again fails DNS, preventing a
full checkout. No Windows build, combined runtime integration tests,
actual re-lift, title replay, or matched gameplay benchmark performed.
The combined XRD profile is still opt-in and needs target validation.
No FPS gain inferred from static call counts or synthetic timing.


## Follow-up: exact four-lane integer FM (Dec 10)

The supplied XRD664 archive contains 5,472 direct FM helper calls in the
23 job C lifts (excluding the separate ELF lift), including 192 in image
20483 and 196 in image 20489. The two images also contain 660 direct FMA
calls combined. These are static source counts; no per-instruction CPU
share or actual execution frequency is established.

The new SPU_AVX2_FLOAT_MUL helper implements the complete four-lane
SPU single multiply using integer significands. Two 24-bit significands
multiply exactly into a 48-bit value; its top bit is 46 or 47.
Discard 23 low bits, normalize the resulting 24/25-bit value by one
more bit if necessary, and re-bias the exponent. The two discarded
parts together implement truncation toward zero. Sign, exponent-zero
payloads, positive zero on underflow, exponent 255 as a finite binade,
and saturation are explicitly handled. No scalar fixup is necessary.
The new path neither executes host floating arithmetic nor depends on
MXCSR rounding/FTZ/DAZ. It intentionally does not reproduce incidental
host FP exception flags raised by the old path. The guest helper contract
is unchanged (not a new FPSCR emulation implementation).

The build option PS3RECOMP_XRD664_AVX2_FLOAT_MUL inherits
PS3RECOMP_XRD_OPTIMIZE. An individual OFF override restores the previous
AVX2 double-width FM helper. The existing ISA and scalar guards remain;
no SSE-only/ARM/FA/FS/FMA/FMS/FNMS path changes, and no ISA flag is forced.
Rebuild existing lifts; no re-lift needed.

### Isolated validation

Clang C17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG with ASan/UBSan:
14,788,608 lane comparisons passed against an independent integer
split/pack reference and the previous double-width vector algorithm
(with exact reference fallback for its rejected lanes). Exhausted
all 512 x 512 pairs of sign/exponent encodings with four selected
fraction patterns and 200,000 random vectors per MXCSR configuration,
four rounding modes and FTZ/DAZ both on and off. Not an exhaustive
test of all possible pairs of 32-bit input words.

Synthetic pinned AMD EPYC 9V74 AVX2, Clang -O3, 1,024 resident
input-vector pairs and 12,000 passes per timed call; seven paired
measurements with alternating old/new order. Operands have exponent
112..143, random signs/fractions, and the second workload replaces
approximately one eighth of each operand's lanes with signed zero.
The old fast path accepts all these products, so no slow-reference
fallback is included in the timed path. Median ns per four-lane vector,
including loop and accumulation:

| Workload | Previous | New | Time reduction |
| --- | ---: | ---: | ---: |
| Ordinary normals | 3.649 | 2.894 | 20.7% |
| Normals and signed zeros | 3.631 | 2.861 | 21.2% |

All benchmark accumulators match. Reproduce on AVX2-capable x86:

```sh
clang -std=c17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_avx2_float_mul.c -o /tmp/test_fm
/tmp/test_fm
clang -std=c17 -O3 -mavx2 -UNDEBUG tests/bench_spu_avx2_float_mul.c -o /tmp/bench_fm
/tmp/bench_fm
python tools/test_xrd_lane_cmake.py
```

The updated real CMake policy fixture passed all six configure/reconfigure
checks with the new fourth SIMD option, including explicit OFF and
cache-override removal. Exact tested helper, fixture, benchmark and
CMake policy/fixture blob hashes checked. The isolated AVX2 tests are
not registered in default CTest so SSE-only hosts are not asked to run
AVX2 code. Production helper wrapper and target definitions are
source-reviewed, not native title compiled. Git checkout still fails
DNS. Windows integration, full SPU float regression suite, captured job
replay and gameplay/FPS remain unverified. Neither instruction counts
nor helper timings establish a frame-rate improvement.


## Follow-up: full-range FMA packing and boundary correction (Dec 10)

Recounted direct calls in the supplied 23 job C lifts, excluding the
separate ELF lift. There are 6,869 FMA, 46 FMS and 1,646 FNMS call sites
(8,561 total). Image 20483 contains 264/4/20 respectively; image 20489
contains 396/4/16 respectively, 704 combined. These are static counts,
not a dynamic instruction or CPU profile.

The existing AVX2 FMA-family path forms an exact binary64 product of
ordinary binary32 operands and adds the third operand. On any inexact
binary32 truncation boundary, it rejected the result and invoked the
per-lane path. It also rejected finite results outside the ordinary
IEEE binary32 range. The new helper retains the exact widened product
and existing ordinary-or-true-zero operand guards. It does not relax
extended/nonordinary input fallback.

For ordinary finite SPU operands, neither product nor sum can overflow
binary64 or underflow its normal range. Away from a 24-bit boundary,
double rounding cannot alter the SPU truncation. On a boundary, subtract
the larger-magnitude addend from the rounded sum. This difference is
exact by Sterbenz (same sign or non-close cancellation), or because
close cancellation itself is exact. Comparing that difference to the
smaller addend in the sum's sign direction detects rounding away from
zero. Only such boundary lanes step one binary64 ULP toward zero before
packing. No assumption of round-to-nearest is needed. The packer extracts
significand and exponent bits directly, re-biases, flushes underflow to
positive zero, preserves exponent 255 as an ordinary SPU binade, and
saturates overflow. Nonfinite results and rejected input encodings retain
the existing exact fallback. No intermediate rounding to IEEE binary32
or separate FM truncation is introduced.

The build switch PS3RECOMP_XRD664_AVX2_FMA_PACK inherits the consolidated
PS3RECOMP_XRD_OPTIMIZE profile. An individual OFF override restores the
previous FMA path. Only AVX2 non-scalar TUs without fast math select it.
FA/FS are deliberately unchanged: the initial pack-only experiment
did not show a consistent improvement for ordinary adds. FM retains its
independent earlier option; SSE-only, ARM, scalar, and AVX-512 paired
fast paths are unchanged (the pair fallback may use the single helper).
Rebuild, no re-lift. As with previous exact helpers, this is about
guest results, not matching incidental host FP status flags.

### Isolated validation and benchmark

Linux Clang 17 C17 -O2 -mavx2 -ffp-contract=off -Wall -Wextra -Werror
-UNDEBUG ASan/UBSan: 6,531,072 binary64 packing lane checks (all sign/
exponent encodings, selected fraction boundaries and random words),
and 19,968,000 FMA/FMS/FNMS lane comparisons against an integer
sum/pack reference and copied previous vector algorithm with exact
reference fallback. Eight MXCSR configurations: four rounding modes
with FTZ/DAZ both off and on. Directed cancellation, wide exponent
gaps, saturation, underflow, zero payloads and extended inputs
included. The isolated test uses the production operand guard and
equivalent integer reference fallback; it is not a full production
wrapper build or exhaustive 96-bit operand enumeration.

Pinned virtual AMD EPYC 9V74 logical CPU 0, Clang 17 -O3 -mavx2
-ffp-contract=off, 1,024 resident input triples and 8,000 passes per
timed call. Seven alternating-order paired measurements with matching
accumulated results. Normal workload uses random signs/fractions and
biased exponents 120..135; mixed workload additionally replaces
approximately one eighth of first-operand exponents with 254 and one
eighth of second-operand exponents with 1. The mixed workload is
deliberately fallback-heavy. Timings include accumulation, loop and
any scalar reference fallback; they do not measure the production
wrapper, actual title operand distribution or FPS.

| Workload | Previous ns/vector | New ns/vector | Time reduction |
| --- | ---: | ---: | ---: |
| Ordinary FMA | 5.340 | 4.970 | 6.9% |
| Mixed extreme exponents | 13.827 | 5.552 | 59.8% |

Reproduce on AVX2-capable POSIX x86:

```sh
clang -std=c17 -O2 -mavx2 -ffp-contract=off -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_avx2_float_pack.c -o /tmp/test_pack
/tmp/test_pack
clang -std=c17 -O3 -mavx2 -ffp-contract=off -UNDEBUG tests/bench_spu_avx2_float_pack.c -o /tmp/bench_pack
/tmp/bench_pack
python tools/test_xrd_lane_cmake.py
```

The updated CMake fixture passed all six configuration/reconfiguration
checks with the fifth SIMD option, including explicit OFF and cache
override removal. Exact tested helper, test, benchmark and CMake
policy/fixture hashes verified. The AVX2 fixture is not registered in
default CTest on potentially SSE-only hosts. Full checkout still fails
DNS; production call site integration is source-reviewed, not compiled.
Native Windows build, the full production float suite, captured job
replay, actual title activation and matched FPS measurements remain
required. No complete native job replacement or guest synchronization
change is included.


## Follow-up: single-shift AVX2 CFLTS/CFLTU (Dec 10)

The supplied 23 job C lifts contain 882 direct CFLTS/CFLTU calls with
literal scales and architectural GPR operands (excluding the separate ELF
lift). The distribution is CFLTS 173: 192, CFLTS 142: 144, CFLTS 160: 1,
CFLTU 173: 544, and CFLTU 148: 1. Image 20483 contains 32 CFLTS calls at
142; image 20489 contains 16 at 142. Static counts are not dynamic frequency
or critical-path attribution.

The exact AVX2 direct conversion already computed the exponent and
significand, clamped two variable shift counts, shifted in both directions,
and selected the direction. The new implementation uses the greatest
non-saturating left shift (7 signed, 8 unsigned): a 24-bit significand
shifted left by this constant still fits in 32 bits. One variable logical
right shift by the difference between that constant and the desired shift
then implements the full non-saturating range. Counts >=32 naturally
produce zero. Saturating lanes are overwritten by the existing signed or
unsigned saturation rule. Exponent-zero significand clearing is needed only
at intermediate scales: for i8 >=47 all exponent-zero magnitudes are
discarded by the right shift; for i8 <=15 signed or <=14 unsigned saturation
already determines the result. In lifted code the scale and signedness
are compile-time constants.

No change to the existing console-unmodelled-lane check, interpreter/lifter
halt policy, or treatment of exponent-zero input at small scales.
Direct helper comparisons cover the existing mathematical model even for
values at which the interpreter/lifter must halt; those tests are not
hardware validation of the unmodelled values.

PS3RECOMP_XRD664_AVX2_FLOAT_TO_INT inherits PS3RECOMP_XRD_OPTIMIZE;
the individual OFF override restores the previous implementation.
The production wrapper selects the new helper only in the existing
AVX2 estimate/conversion branch; other ISA and scalar paths are unchanged.
Existing lifts need only a rebuild, not a re-lift.

### Isolated validation

Clang 17 C17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG with ASan/UBSan:
16,777,216 lane comparisons passed against an independent scalar
shift/saturation reference and a copy of the previous vector arithmetic.
Both signednesses, all 256 scales, every sign/exponent pair with selected
fraction patterns, random input words, four MXCSR rounding modes, and
FTZ/DAZ on/off. This is not exhaustive over all 32-bit fractions or
a real job replay.

Pinned virtual AMD EPYC 9V74, Clang 17 -O3 -mavx2, 1,024 resident vectors
of uniformly generated random words, 18,000 passes per timed call,
seven paired measurements with alternating order. Median ns per four-lane
conversion including loop and accumulation overhead:

| Operation (RI8) | Previous | New | Time reduction |
| --- | ---: | ---: | ---: |
| CFLTS (173) | 1.729 | 1.203 | 30.4% |
| CFLTU (173) | 1.654 | 0.976 | 41.0% |
| CFLTS (142) | 1.691 | 1.181 | 30.2% |

All benchmark accumulators match. The distribution is synthetic; actual
operand mix, register allocation and processor can alter the result.

```sh
clang -std=c17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_avx2_float_to_int.c -o /tmp/test_cfl
/tmp/test_cfl
clang -std=c17 -O3 -mavx2 -Wall -Wextra -Werror -UNDEBUG tests/bench_spu_avx2_float_to_int.c -o /tmp/bench_cfl
/tmp/bench_cfl
python tools/test_xrd_lane_cmake.py
```

The real CMake policy fixture passed six configure/reconfigure configurations
for all six new SIMD options, including individual OFF overrides and their
removal. It now derives the expectation and override arguments from the
option list. Exact tested helper, fixtures, benchmark and policy blob hashes
verified. The previous FMA commit is present on PR #63. Git ls-remote
still fails DNS, so production wrapper/target wiring is source-reviewed,
not full-title compiled. No Windows integration, combined production
regression suite, generated-job replay or gameplay/FPS measurement.


## Follow-up: insertion-control tables and bounded LS/GPR regions (Dec 10)

The supplied 23 job C lifts contain 6,427 direct insertion-control helper
calls (C(B/H/W/D)D/X), including 5,350 CWD calls. Image 20483 contains 186
such calls, image 20489 contains 182. The two hot images have 3,712 direct
LS read and 1,675 LS write calls combined. These are static source counts,
not measured dynamic frequencies.

### Native insertion controls

Extend the existing PS3RECOMP_XRD664_X86_BYTE_MASKS override (no new
build flag) to all eight insertion-control generators. Their address
dependence is bounded to the low four bits. A total of 30 immutable
16-byte controls (480 bytes, potentially replicated across TUs) replaces
variable byte/halfword/word/dword stores into a temporary or the existing
CWD comparison/blend. Preserve all architectural control words and
the preferred-slot byte ordering. Address addition in the new path is
unsigned and wraps before selecting the low bits. The original helpers,
including CWD reference, remain available. SSE4.1 non-scalar x86 only;
no new ISA flags, no re-lift. The dynamic general SHUFB decoder itself is
unchanged; this change precomputes control generation rather than proving
an elimination of repeated dynamic selector decoding.

Clang C17 SSE4.1-only and AVX2 ASan/UBSan fixtures passed 1,280,000
control and composed-SHUFB comparisons per build, including immediate
and indexed address additions and random data. The exact control table
and tested fixture/benchmark blob hashes match. Synthetic AVX2 pinned
one-logical-CPU benchmark, 1,024 resident random addresses, 18,000 passes
per timed call, seven alternating-order pairs: median CWD control
generation 0.516 -> 0.290 ns/vector (43.8% lower), including input load
and accumulation. The old benchmark uses a copied previous SSE4.1
compare/blend, not the full title. Byte/halfword/dword copied stack
construction also improved in this fixture; their timings are not
representative of necessarily inlined use in real lifted functions.

```sh
clang -std=c17 -O2 -msse4.1 -mno-avx -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_x86_insert_masks.c -o /tmp/test_insert
/tmp/test_insert
clang -std=c17 -O3 -mavx2 -UNDEBUG tests/bench_spu_x86_insert_masks.c -o /tmp/bench_insert
/tmp/bench_insert
```

### LS/GPR regions

Generation-time PS3RECOMP_SPU_LS_GPR_REGIONS inherits the XRD profile
and requires PS3RECOMP_PROMOTE_SPU_GPRS. Independent explicit OFF values
remain respected. It operates on remaining original provenance-tagged
statements after the existing MFC/LS/pair and closed-CFG passes, before
ordinary GPR promotion. A candidate must have contiguous decoded PCs,
4..16 statements, at most 16 distinct GPRs, at least two LS operations,
a proven by-value integer/helper assignment and useful cross-LS local
reuse. Extra by-value helpers (including general dynamic SHUFB) retain
their existing extra-region option. No floating arithmetic/conversion,
context-aware instructions, synthesized shuffles, labels, channel calls,
interrupt checks or unknown text crosses the region.

The fast arm requires both SPU_LS_PROBES=0 and the existing
spu_ls_forward_allowed(ctx) private-job and interrupt guard. All original
LS reads and writes remain in program order through the original
accessors, even for aliasing and wrapped addresses. Reuse C locals for
previously defined GPRs, including load results and subsequent address/
store operands; materialize every written GPR on exit. The original
statement sequence remains in the fallback. Compile-time probe-enabled
builds select the original path. The profile does not disable probes;
explicitly select PS3RECOMP_SPU_LS_PROBES=OFF only for a suitable
performance build. Re-lift required. This pass exposes more local values
to the host compiler and may help common shuffle-control decoding; no
measured native register-spill or whole-job speedup is claimed.

A text-only shape scan of the existing 23 job lifts, with line adjacency
used as an illustrative proxy for decoded PC provenance, found 1,530
candidate regions, 123 in image 20483 and 119 in image 20489. This is not
a re-lift or guaranteed activation count: the real pass requires decoder
tags and rejects prior rewritten regions.

Validation: tools/test_spu_ls_gpr_regions.py passed its boundary/provenance
fixture and compiled differential C fixture (Clang C17 -O2 ASan/UBSan,
1,040 cases per probe setting, 2,080 total). Sixty-five source sequences
with eight randomized initial states and both private-guard outcomes;
compare all 128 GPRs, the full 256 KiB LS, and the ordered address/value/
diagnostic access log. Includes register/address aliases, unaligned and
wrapped addresses, dynamic SHUFB and mixed integer operations.
The fixture uses a mock context and scalar LS/instruction helpers, not
the real runtime. Existing register-region shape fixture, four prior
region/liveness Python tests and the flag resolver's 125 precedence
combinations plus diagnostic isolation passed. Tested generator, policy
and fixtures verified by Git blob hash.

```sh
python tools/test_spu_ls_gpr_regions.py
python tools/test_spu_xrd_flags.py
python tools/test_register_regions.py
```

Fresh-generation CMake dependencies and pipeline provenance include the
new module. Production lifter/wrapper integration remains source-reviewed.
Git ls-remote fails DNS in the execution environment; no full checkout,
Windows build, actual title re-lift, production LS/spill benchmark or
gameplay FPS measurement. The archive contents are unchanged and not
committed.


## Follow-up: quadword bit operations and vector CLZ (Dec 10)

The six bit-level quadword operations and CLZ have 1,405 direct helper
calls in the 23 supplied job C lifts. The counts are SHLQBII 387,
ROTQBII 94, ROTQMBII 496, SHLQBI 4, ROTQBI 4, ROTQMBI 2 and CLZ 418.
The two attributed job images contain 64 ROTQMBII and 64 CLZ calls
combined. These are static source counts, not dynamic frequencies.

The new SSE4.1-capable path retains the four SPU words in a host vector.
For a shift of n bits (n = count & 7), shift each word by n and carry
the adjacent word's high/low bits with a complementary shift of 32-n.
The rotate uses a wrapped adjacent-word permutation; logical shifts
zero the missing word. A SIMD shift by 32 contributes zero, so a zero
count is naturally the identity without a special scalar branch.
Immediate and register counts use the same exact helper. The negative
count mapping for ROTQMBI/ROTQMBII is computed with unsigned subtraction.

CLZ also stays in the vector. Conversion to binary32 of the upper 24
bits (or the original low byte when the upper bits are zero) is exact
under every MXCSR rounding mode. Extract its exponent, compensate for
the eight-bit displacement, and compute the leading-zero count. A zero
input clamps to 32. No guest floating-point state is read or written.

The new build option PS3RECOMP_XRD664_X86_INTEGER_LANES inherits
PS3RECOMP_XRD_OPTIMIZE and can be individually overridden OFF. The
existing SSE4.1/non-scalar x86 guard applies. Scalar and ARM paths
are unchanged; no compiler ISA flag is forced. Existing lifts require
only a rebuild.

### Isolated differential validation and benchmark

Clang C17 -O2 -Wall -Wextra -Werror -UNDEBUG with ASan/UBSan:
SSE4.1-only and AVX2 builds each passed 483,072 quadword vector
comparisons and 3,201,024 CLZ lane comparisons. The quadword tests
compare the copied previous scalar hi/lo algorithm and an independent
bit-index reference: every single-bit position and effective count,
plus 20,000 random vectors with randomized high count bits. CLZ checks
all powers of two and neighbors, zero, all-ones and randomized words
against a scalar builtin and an independent leading-bit loop; all
four MXCSR rounding modes and FTZ/DAZ both on and off. Exact tested
helper, fixture and benchmark blobs checked.

Synthetic pinned virtual AMD EPYC 9V74, Clang -O3 -mavx2 or
-msse4.1 -mno-avx, 1,024 resident vectors with varied leading zeros and
random effective counts, 18,000 passes per timed call, seven
alternating-order pairs. Median ns per 128-bit operation, including
loop and accumulation overhead:

| Operation | SSE4.1 previous | SSE4.1 new | AVX2 previous | AVX2 new |
| --- | ---: | ---: | ---: | ---: |
| Variable left | 2.479 | 1.054 | 2.372 | 0.805 |
| Variable right | 2.442 | 1.017 | 2.502 | 0.817 |
| Variable rotate | 2.460 | 1.029 | 2.471 | 0.886 |
| Immediate right (3) | 2.066 | 0.536 | 2.071 | 0.476 |
| CLZ | 1.793 | 1.037 | 1.565 | 0.862 |

The previous path is compiled from its copied C algorithm with the
same ISA flags and optimization level; all benchmark accumulators
match. The operand mix and processor/compiler ISA can change the
result, especially if the old scalar CLZ uses hardware LZCNT.
These are not measured title-level gains.

```sh
clang -std=c17 -O2 -msse4.1 -mno-avx -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_x86_integer_lanes.c -o /tmp/test_lanes
/tmp/test_lanes
clang -std=c17 -O3 -mavx2 -UNDEBUG tests/bench_spu_x86_integer_lanes.c -o /tmp/bench_lanes
/tmp/bench_lanes
python tools/test_xrd_lane_cmake.py
```

The seven-option CMake policy fixture passed all six configure/
reconfigure checks. Production wrapper and target integration are
source-reviewed, not full-title-compiled.

### Rejected SHUFB experiments

A repeated-control experiment predecoded two PSHUFB masks that zero
the opposite source and special lanes, plus a special-selector fill
vector. Applying each control used two shuffles and ORs, instead of
the existing two shuffles, blend and fill OR. It passed 931,072 vector
comparisons per SSE4.1/AVX2 build against the previous SIMD and scalar
byte-index semantics (all selectors, random data and same-source
operands). But the four-shuffle shared-control synthetic benchmark,
with both paths available for compiler common-subexpression
elimination, regressed: SSE4.1 median 0.576 -> 0.694 ns/shuffle and
AVX2 median 0.529 -> 0.619. Do not enable or commit this helper.
A text-only scan also found 134 immediate adjacent insertion-generator
and SHUFB pairs among the 23 job lifts, none in either attributed
image. No insertion-pair-specific rewrite is added. The existing
general SHUFB path and all prior register-region guards remain unchanged.

Full git checkout still fails DNS in this environment. No native
Windows integration, actual job replay, captured spill benchmark or
gameplay/FPS measurement. The supplied archive was not modified or
committed.


## Follow-up: vector bit-mask expansion and gather (Dec 10)

The supplied 23 job lifts have 338 dynamic FSM, 2 FSMH, 2 FSMB,
12 GB, 4 GBH and 4 GBB helper call sites (362 total). Images 20483
and 20489 contain seven and five FSM sites respectively, and no
other dynamic mask/gather sites in this set. They also contain 14
CG sites each; across the 23 lifts there are 377 CG sites. The 2,330
FSMBI calls have immediate operands, so that helper is unchanged.
These counts are static text counts, not measured frequencies.

The new SSE4.1-capable mask helpers expand the preferred word's
low bits by broadcasting or shuffling it, ANDing against
lane-specific bit constants and comparing for equality. The gather
helpers reverse architectural word groups, shift the selected
low bits into sign positions and extract a native movemask.
GBH uses signed packing of 16-bit all-zero/all-one lanes.
The scalar-result gathers explicitly zero all nonpreferred words.
The word/halfword/byte ordering matches the existing scalar
references, including the within-word endian permutation.
No guest-memory, channel, synchronization or floating arithmetic
changes. Use the existing PS3RECOMP_XRD664_X86_INTEGER_LANES option
in the consolidated XRD profile; no new flag. SSE4.1/non-scalar
x86 guard retained. Existing generated sources require a rebuild
only. Immediate FSMBI and ARM/scalar paths are unchanged.

### Tests and measurements

Clang 17 C17 -O2 -Wall -Wextra -Werror -UNDEBUG, ASan/UBSan,
SSE4.1-only and AVX2 builds each passed 2,079,648 vector equality
checks: six scalar-reference comparisons and three inverse
expansion/gather checks per input. All 65,536 preferred-word
low-halfword values, random high bits and other words, generated
byte masks, and 100,000 random vectors included. Exact tested
helper and fixture/benchmark blob hashes verified.

Synthetic pinned virtual AMD EPYC 9V74, Clang -O3, 1,024 resident
input vectors, 18,000 passes per timed call, seven alternating
old/new paired measurements. Median ns/vector including loop
and accumulation overhead:

| Helper | SSE4.1 old | SSE4.1 new | AVX2 old | AVX2 new |
| --- | ---: | ---: | ---: | ---: |
| FSM | 1.614 | 0.322 | 1.468 | 0.302 |
| FSMH | 1.820 | 0.470 | 1.948 | 0.308 |
| FSMB | 3.699 | 0.402 | 3.586 | 0.391 |
| GB | 0.903 | 0.567 | 0.903 | 0.522 |
| GBH | 2.743 | 1.072 | 2.722 | 0.593 |
| GBB | 4.410 | 0.586 | 5.613 | 0.551 |

These compare copies of the previous scalar implementation,
compiled with the same flags, not full lifted jobs. The benchmark
accumulators agree; differential tests check the complete vectors.
Results vary with surrounding code and register pressure. These
are not title-level gains.

An alternative CG implementation using the bitwise carry formula
passed 400,000 independent scalar carry comparisons per ISA, but
regressed in the initial synthetic benchmark: AVX2 median
0.356 -> 0.501 ns/vector, SSE4.1 0.430 -> 0.748. That candidate
is not committed; existing CG is unchanged.

```sh
clang -std=c17 -O2 -msse4.1 -mno-avx -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_x86_bit_masks.c -o /tmp/test_masks
/tmp/test_masks
clang -std=c17 -O3 -mavx2 -UNDEBUG tests/bench_spu_x86_bit_masks.c -o /tmp/bench_masks
/tmp/bench_masks
```

### Cumulative isolated regression rerun

Recompiled and ran all 12 previous isolated SIMD test variants
with current PR helper/test blob hashes verified, plus the two
new mask test variants. All 14 passed under ASan/UBSan.
Re-ran the existing register-region occurrence-provenance
fixture, eight Python generator/region tests (including 1,040
compiled mock-runtime cases per LS probe setting), and the
seven-option real CMake configure/reconfigure fixture (six
configurations). All passed. The initial combined test command
timed out during the second LS probe configuration; a separate
rerun completed all eight tests and the CMake fixture.
This is isolated and mock-runtime validation, not an integrated
build or the full repository regression suite.

Git ls-remote remains DNS-blocked. Wrapper integration is
source-reviewed only; no full checkout, Windows game build,
actual re-lift, job replay or FPS measurement. No game files
from the supplied archive were changed or committed.


## Follow-up: immutable descriptor staging and borrowed cached plans (Dec 10)

The existing immutable job snapshot path reads every DMA list entry
through job_g64, which performs two snapshot-or-live bounds checks.
A complete list needs only one span check before both copy loops.
The new SPU_JOB_DIRECT_STAGE launch default inherits the existing
XRD profile; explicit OFF preserves the previous reader. Require
both immutable image and descriptor copies, descriptor size 128
or 256, at most four cache entries, total list bytes within the
descriptor, and no 32-bit descriptor EA wrap. The verified span
starts at byte 48; the same big-endian entry values are used by
the original cache-then-input loops, including the input size mask.
No change to guest payload addresses, copy order, skip/break
conditions, alignment, MFC operations, job reset or completion.
Malformed/truncated/wrapped spans retain the original per-entry
reader and its live-guest fallback. The new guard verifies only
descriptor-list coverage, not the validity of arbitrary guest DMA
payload addresses. It is not new guest-descriptor validation.
No re-lift required.

The existing stage planner previously returned success only for
merged copies. It now distinguishes invalid, valid-unmerged, and
merged while retaining the historical merge-only API for other
callers. When both SPU_JOB_COALESCE_DMA and SPU_JOB_PLAN_CACHE
are explicitly enabled, consume a valid worker-private plan
directly, including unmerged or empty lists, instead of copying
the whole plan and re-reading the list on unmerged hits. Search
the four slots starting with the last hit; exact descriptor list
bytes and all scalar key inputs still determine reuse. Cache
only source EA/LS/size geometry, not guest payloads or live
pointers. The borrowed plan is consumed before job execution,
with no callback or subsequent stage-cache access. Invalid
plans fall back to the existing copy loops. Wrapped/truncated
descriptor spans are excluded from coalesced/cached dispatch too.
Reset-plan cache behavior is unchanged.

### Isolated validation

Clang C17 -O2 -Wall -Wextra -Werror -UNDEBUG ASan/UBSan:
- Existing 1,000-iteration job-plan cache fixture and its directed
  reset geometry/cache-key cases passed with the unchanged public API.
- New borrowed-plan fixture: 200,014 plan checks (142,012 accepted,
  58,002 rejected; 100,026 cache hits and 99,988 misses as counted
  by unchanged insertion counter, including noncacheable requests).
  Compared acceptance and layout to independent 64-bit unmerged
  reference, including skipped entries, list/count limits, EA wrap,
  changed addresses, alignment and cached rejection. 699 accepted
  executions compared all 256 KiB of LS with fresh randomized guest
  payloads and untouched padding. No real SPU job replay.
- New snapshot-span fixture: 100,000 random span checks (14,481
  accepted, 85,519 rejected), 168,636 unaligned big-endian entry
  comparisons and explicit maximum-EA/count boundaries.
- Runtime profile precedence/diagnostic-isolation fixture passed
  with compiled profile at 0 and 1, including individual override
  and explicit checks that the cache/coalesce flags stay independent.

Exact tested source blob hashes checked. Both new portable C fixtures
registered in the existing CTest block, with assertions retained.
Production spurs_job.c integration and full CMake target wiring
are source-reviewed only.

### Synthetic preparation microbenchmarks

Pinned virtual AMD EPYC 9V74 logical CPU 0, Clang -O3, 1,024
resident descriptors and small 16..64-byte payloads in a 64 KiB
mock guest buffer. Seven paired medians, alternating execution
order. Timings include actual memcpy calls and layout/accumulation
arithmetic, not reset, dispatch, MFC or lifted execution.
The direct-reader benchmark uses copied job_g32/job_g64
snapshot-or-live reads, valid nonwrapping descriptors, varying
descriptor EAs and 512 passes per timed call.

| DMA entries | Cache entries | Prior reader ns/job | Direct reader ns/job | Reduction |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 0 | 7.381 | 6.501 | 11.9% |
| 4 | 2 | 28.702 | 23.905 | 16.7% |
| 12 | 2 | 68.052 | 51.747 | 24.0% |

Separate cache benchmark, 128 passes per timed call, nonadjacent
sources (unmerged lists). Direct column already uses prevalidated
snapshot bytes without cache lookup, not the previous bounds-
checking production reader. All checksum accumulators match.

| Repeated keys | DMA+cache | Uncached direct ns/job | Previous cache ns/job | Borrowed cache ns/job |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 1+0 | 5.042 | 23.576 | 13.025 |
| 1 | 4+2 | 24.487 | 31.056 | 27.205 |
| 1 | 12+2 | 50.628 | 58.288 | 52.534 |
| 4 | 1+0 | 4.827 | 24.407 | 14.587 |
| 4 | 4+2 | 22.288 | 34.577 | 29.670 |
| 4 | 12+2 | 50.874 | 65.325 | 56.452 |
| 1024 | 1+0 | 4.642 | 36.214 | 30.897 |
| 1024 | 4+2 | 21.935 | 56.076 | 50.431 |
| 1024 | 12+2 | 49.990 | 96.551 | 91.828 |

The improved cached path is 4.9--44.8% faster than the previous
cached path in these tests, but slower than the direct uncached
loop in every tested scenario. Do not turn plan caching or
coalescing on by default based on this experiment. No measured
title descriptor locality or preparation critical-path fraction.
Large/adjacent payloads may behave differently.

```sh
clang -std=c17 -O2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_stage_cached_view.c -o /tmp/test_stage_view
/tmp/test_stage_view
clang -std=c17 -O2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_stage_snapshot.c -o /tmp/test_stage_span
/tmp/test_stage_span
clang -std=c17 -O3 -UNDEBUG tests/bench_spu_stage_cached_view.c -o /tmp/bench_stage_view
/tmp/bench_stage_view
clang -std=c17 -O3 -UNDEBUG tests/bench_spu_stage_snapshot.c -o /tmp/bench_stage_span
/tmp/bench_stage_span
```

Git ls-remote still fails DNS; no full checkout, native Windows
build, actual job replay, matched phase profile or gameplay FPS
measurement. No game files modified or committed. These are
preparation-loop microbenchmarks, not frame-rate predictions.


## Follow-up: skip overwritten image prefix in write-watch reset (Dec 10)

The write-watch path clears all dirty LS bytes from the preceding job,
then clears non-LS context state, resets the watch and stages the next
image. The exact image prefix is already known and is always overwritten.
It need not be zeroed first, just as in the existing non-watch prefix
initializer. Request only the dirty LS suffix after that validated
prefix. Keep the original full-allocation GetWriteWatch query and
per-page clipped memset, the full non-LS reset, watch reset before any
staging and all existing failure fallbacks. The omitted prefix becomes
dirty again when staging occurs, so a later smaller image correctly
clears any exposed suffix. No guest state is retained at entry.
New allocations remain zero-filled; an invalid watch extent disables
tracking and uses the existing reset fallback. No change to MFC,
synchronization, completion, job lifetime or image copy order.

The supplied raw binaries for image 20483 (6E7DE3E6FC4F280F) and
20489 (A96F7BFCEB376D57) have exact sizes 26,592 and 29,408 bytes.
Those sizes are used in the isolated reset benchmark; actual dirty
page distributions are not available from the title.

No additional flag. The existing SPU_JOB_RESET_WRITE_WATCH option,
which inherits the XRD profile, controls the Windows-only path.
No re-lift. The native kernel APIs and FLS allocation policy are
unchanged. The MFC engine (520 bytes on x64) retains full initialization;
its queue state was not proven safe to omit across all consumers.

### Validation and measurement

Clang C17 -O2 -Wall -Wextra -Werror -UNDEBUG ASan/UBSan: the portable
dirty-range helper passed 6,000 full-buffer comparisons with random
clipped intervals and arbitrary reported page ranges, including
unsorted/duplicate entries, plus 4,000 consecutive modeled job
lifetimes with growing/shrinking/full image prefixes, sparse writes,
simulated full-suffix fallback and overflow guards. Entire modeled
allocation compared, including bytes outside the LS interval.
The model tracks writes and clears its page set before staging;
it is not an implementation of Windows write-watch or its failure
state. The three tested source blobs match the published hashes.

Pinned virtual AMD EPYC 9V74 logical CPU 0, Clang -O3, 12,000
clear-plus-image-copy iterations per timed call, seven paired
alternating-order medians. Resident 256 KiB LS with a 2,112-byte
allocation offset and modeled 4 KiB pages. Includes page clipping,
actual zeroing and the next full image copy; excludes GetWriteWatch,
ResetWriteWatch, context allocation, non-LS reset, DMA and job execution.

| Image prefix (bytes) | Reported pages | Previous ns/job | Prefix only ns/job | Reduction |
| ---: | ---: | ---: | ---: | ---: |
| 26,592 | 12 | 900.169 | 667.052 | 25.9% |
| 26,592 | 33 | 1760.940 | 1607.289 | 8.7% |
| 26,592 | 67 | 2963.344 | 2691.646 | 9.2% |
| 29,408 | 12 | 933.408 | 667.851 | 28.5% |
| 29,408 | 33 | 1731.333 | 1489.824 | 13.9% |
| 29,408 | 67 | 3123.090 | 2810.635 | 10.0% |

An adjacent-dirty-range merging candidate also passed the portable
fixture, but did not reliably beat prefix-only per-page clearing;
the initial full-page cases regressed versus prefix-only. It is
not included. These are isolated resident-buffer measurements,
not native Windows reset timings or measured FPS improvements.

```sh
clang -std=c17 -O2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_job_watch_clear.c -o /tmp/test_watch
/tmp/test_watch
clang -std=c17 -O3 -Wall -Wextra -Werror -UNDEBUG tests/bench_spu_job_watch_clear.c -o /tmp/bench_watch
/tmp/bench_watch
```

CTest registers the portable fixture and a Windows-only regression
using real GetWriteWatch/ResetWriteWatch and FLS context reuse for
256 successive lifetimes (skips if write-watch allocation is
unavailable). The latter is source-reviewed and unrun in this
Linux environment. Full checkout remains DNS-blocked. No Windows
SDK build, actual title replay, live phase profile or FPS claim.
No supplied game files modified or committed.


## Follow-up: direct immutable descriptor header decode (Dec 14)

Extend the existing SPU_JOB_DIRECT_STAGE option (no new flag) to the
nine header fields parsed before context allocation. Only immutable
image+descriptor snapshots of 128/256 bytes that do not wrap the
32-bit guest address space use the direct path. Preserve low binary EA
extraction (discard upper word and clear bit zero), quadword byte
sizes, DMA entry counts and all subsequent clamping/defaults/layout
arithmetic. Keep the original sequential field reads and live-guest
fallback for every other descriptor and when the option is disabled.
List admission, payload reads, reset, copy ordering and worker behavior
are unchanged. No re-lift required.

### Validation and measurement

Clang 17 C17 ASan/UBSan, -O2 -Wall -Wextra -Werror -UNDEBUG:
200,000 randomized unaligned header cases (26,981 direct and 173,019
fallback), all nine fields compared to the previous arithmetic in both
switch settings; null, truncated, unsupported-size, wrapping, exact
end-of-address-space, zero and all-one descriptors included. Mock
fallback read counts agree; this is a model, not live guest memory.
The exact helper and fixture blob hashes match the tested local sources
(c4f4d6431317f239a50123518af46f2c934a8709 and
42e5366cf93e0d29951375c0e7378faaeb50c4c8). The unchanged dependency
spu_stage_copy_plan.h also matched its repository blob hash
c3e2938e86111bac8ae4d4316f257862b92356b4.

Pinned Intel Xeon Platinum 8573C logical CPU 2, Clang -O3,
256 resident alternating 128/256-byte snapshots, two million decodes
per arm, seven alternating-order pairs: median 18.974 -> 5.628
ns/header (70.3% lower). Includes loop/field reduction overhead;
the baseline copies the original reader and uses ordinary mock
memory reads for the untaken fallback arm. This is an isolated
microbenchmark, not a production wrapper or FPS measurement. Absolute
saving about 13 ns/header; no title-level speedup inferred.

```sh
clang -std=c17 -O2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_job_header.c -o /tmp/test_header
/tmp/test_header
clang -std=c17 -O3 -Wall -Wextra -Werror -UNDEBUG -D_POSIX_C_SOURCE=200809L -DSPU_JOB_HEADER_BENCH tests/test_spu_job_header.c -o /tmp/bench_header
taskset -c 2 /tmp/bench_header
```

Portable fixture registered with CTest; runtime integration and
CMake registration source-reviewed, not compiled together. Direct
Git checkout still fails DNS. No native Windows integration,
actual job replay, game files, phase profile or FPS measurement.
The previous supplied raw-image archive was not present in this
environment; no new title-specific frequency attribution.


## Follow-up: exact native halfword multiply, byte sum, sign extension
and extended carry/borrow (Dec 14)

Seven existing x86 integer helpers now avoid unnecessary dword
multiplication, scalar byte extraction or 64-bit lane widening:

* MPYH uses one halfword shift and PMULLW. Only the high product
  halfword contributes, so signedness cannot change the low 16 bits.
* MPYHH uses PMADDWD with the other halfword zero; MPYHHU combines
  unsigned high and low halfword products in the original word order.
* SUMB sums adjacent unsigned bytes with PMADDUBSW (maximum pair 510,
  no saturation), then PMADDWD (maximum word sum 1020). RB occupies
  the high halfword, RA the low halfword, exactly as before.
* XSWD duplicates the odd word of each SPU doubleword and inserts
  the corresponding sign fill in its even word.
* CGX uses unsigned add overflow or all-ones sum with incoming bit
  zero set; BGX uses unsigned RB > RA or equality with incoming bit
  zero set. All other bits of the third operand remain irrelevant.

No new flag: these use PS3RECOMP_XRD664_X86_INTEGER_LANES (inherits
the opt-in XRD profile). Existing SPU_X86 SSE4.1/non-scalar guard,
original fallback and ARM paths are preserved. No new ISA flag
for production; rebuild existing lifts, no re-lift. No changes
to queue ordering, memory synchronization or architectural state
commits. No archive of the title's generated jobs was available in
this session, so no static or dynamic frequency attribution is made.

### Validation and measurements

Clang 17 C17, -O2 -Wall -Wextra -Werror -UNDEBUG, ASan/UBSan:
3,726,968 full-vector comparisons per SSE4.1-only and AVX2 build.
Each of 266,212 inputs is compared against the previous x86
arithmetic and an independent scalar formulation for all seven
operations. Covers all 65,536 halfword patterns with randomized
other operands, selected signed/unsigned extrema, 200,000 randomized
vectors including equality and complement cases, and both carry bits.
GCC 14.2 also passed both builds without sanitizers. A standalone
CMake Release build of the new CTest registration passed (1/1);
the test has a baseline x86-64 launcher that skips on an unsupported
host. This does not validate the full project CMake build.

Pinned Intel Xeon Platinum 8573C logical CPU 0, Clang 17 -O3,
four independent accumulators, 256 resident vector inputs, four
million operations per timed arm, seven alternating-order pairs.
Medians in ns/four lanes, including loop/accumulation/load costs:

| Helper | SSE4.1 old | SSE4.1 new | AVX2 old | AVX2 new |
| --- | ---: | ---: | ---: | ---: |
| MPYH | 0.721 | 0.406 | 0.742 | 0.452 |
| MPYHH | 0.575 | 0.500 | 0.720 | 0.600 |
| MPYHHU | 0.814 | 0.651 | 0.787 | 0.706 |
| SUMB | 5.211 | 1.122 | 5.542 | 1.030 |
| XSWD | 0.640 | 0.472 | 0.664 | 0.363 |
| CGX | 1.844 | 1.108 | 1.806 | 1.433 |
| BGX | 2.121 | 1.005 | 2.197 | 1.234 |

MPYU and ORX alternatives were rejected after two preliminary
benchmark passes: MPYU was inconsistent across ISAs/runs and ORX
was slower (second AVX2 run 0.691 -> 0.770 ns/vector). Both
passed correctness but their original implementations remain.
The final benchmark includes only the retained helpers.

```sh
clang -std=c17 -O2 -msse4.1 -mno-avx -mno-avx2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_x86_integer_misc.c -o /tmp/test_misc
/tmp/test_misc
clang -std=c17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_x86_integer_misc.c -o /tmp/test_misc_avx2
/tmp/test_misc_avx2
clang -std=c17 -O3 -mavx2 -Wall -Wextra -Werror -UNDEBUG -D_POSIX_C_SOURCE=200809L -DSPU_MISC_BENCH tests/test_spu_x86_integer_misc.c -o /tmp/bench_misc
taskset -c 0 /tmp/bench_misc
```

Exact local tested blob hashes: helper
2242c6d1e444e06356eebb77b8be0194774924f1; fixture
ac24b90fe7a5095306fca6f143abf167492581cc. GitHub blob hashes
match. Full Git checkout still fails DNS; wrapper integration and
full-project registration are source-reviewed only. Windows
build, production regression suite, actual job replay, AMD host
performance and XRD664 gameplay FPS remain unmeasured.
These isolated results are not a frame-rate speedup claim.


## Follow-up: lower-cost exact AVX2 reciprocal estimate lookup (Dec 14)

The previous AVX2 FREST and FRSQEST helpers look up each fraction
by permuting every eight-entry row (four or eight rows) and blending
the results. Retain the measured 32/64-entry production fraction
tables and the exact integer exponent/sign rules. FREST instead
extracts four bounded indices and loads the four scalar entries;
FRSQEST uses one AVX2 gather with four bounded indices. FREST's
exponent is max(253-exp,0), patched to 255 at exp=0. FRSQEST retains
190-(exp+1)/2 and the exp=0 patch. Sign preservation for FREST and
the unsigned FRSQEST result are unchanged. No approximate host
reciprocal, floating arithmetic, guest-state or memory-order change.
FI interpolation is unchanged.

The new independent build override
PS3RECOMP_XRD664_AVX2_ESTIMATES inherits PS3RECOMP_XRD_OPTIMIZE
(default OFF). Disable independently with
-DPS3RECOMP_XRD664_AVX2_ESTIMATES=OFF if a target CPU has unfavorable
gather behavior. Only existing AVX2 non-scalar translation units
use the alternative; SSE2, ARM and scalar paths and the original
AVX2 path remain. Existing lifts need a rebuild, not a re-lift.
The production LUT data and its existing provenance review marker
are unchanged. No title archive or new static/dynamic frequency
attribution was available in this session.

### Validation and measurement

Clang 17 C17 ASan/UBSan (-O2 -mavx2 -Wall -Wextra -Werror
-UNDEBUG) and GCC 14.2 at -O2 each passed 9,083,136 differential
lane comparisons (283,848 vector-pair cases, four operations/pairs,
two references, four lanes). All 256 exponents, both signs, all
fraction-table indices, selected low-bit and boundary patterns,
250,000 randomized pairs, direct estimates and both composed
estimate->FI results. Compares to the copied previous AVX2
arithmetic and scalar integer formulation; the fixture's 96
fraction values were checked against the production source.
The exact tested helper and fixture blobs match
24c81b3b3570d7681ef37008c08546b97e8c5bc2 and
a2fba3a8313d8786662a35af4ed3fc2130933d54.

Standalone Release CMake/CTest using the new fixture registration
passed (1/1); the baseline x86-64 launcher skips when AVX2 is
unavailable. The exact updated policy and reconfigure test
(351c7e1741fda91f17f1c04c2ea17cba728e98d5 and
7e0c161356d188a4069afececde8d19a03136635) passed all six real
configure/reconfigure configurations for eight SIMD options,
including explicit OFF, override removal and profile OFF.

Pinned Intel Xeon Platinum 8573C logical CPU 2, Clang 17 -O3,
256 resident input vectors, four million iterations per timed arm,
seven alternating-order pairs. Independent throughput uses four
accumulators; dependent chains feed each estimate into unchanged
FI, XOR a varying input and feed the result into the next estimate.
Both are isolated synthetic workloads, not a title instruction mix.

| Operation | Previous ns/iteration | New ns/iteration | Reduction |
| --- | ---: | ---: | ---: |
| FREST independent | 4.306 | 3.265 | 24.2% |
| FRSQEST independent | 6.957 | 2.556 | 63.3% |
| FREST + FI dependent | 15.229 | 13.834 | 9.2% |
| FRSQEST + FI dependent | 18.013 | 16.791 | 6.8% |

The FREST gather alternative improved independent throughput but
regressed the dependent estimate+FI chain in a preliminary run
(14.891 -> 17.589 ns with the preliminary FI candidate). The
alternative FI variable-shift/single-zero-check implementation
was not consistently faster (repeat independent median
3.261 -> 3.381 ns). Rejected both; selected the FREST scalar lookup
and FRSQEST gather only. The final comparisons use unchanged FI
in both arms.

```sh
clang -std=c17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_avx2_estimates.c -o /tmp/test_est
/tmp/test_est
clang -std=c17 -O3 -mavx2 -Wall -Wextra -Werror -UNDEBUG -D_POSIX_C_SOURCE=200809L -DSPU_ESTIMATE_BENCH tests/test_spu_avx2_estimates.c -o /tmp/bench_est
taskset -c 2 /tmp/bench_est
python tools/test_xrd_lane_cmake.py
```

Full checkout still fails DNS; production wrapper/CMake target
integration source-reviewed only. The existing
runtime/spu/tests/test_spu_float_est.c can exercise the public
wrappers after a full checkout by enabling SPU_AVX2_ESTIMATES=1
with the existing AVX2 compiler flags. That full regression,
native Windows build, AMD-host timing, actual job replay and
gameplay FPS remain unverified. Do not interpret the isolated
results as an XRD664 speedup.


## Follow-up: coherent single-line MFC PUT specialization (Dec 14)

When the existing SPU_DMA_SMALL_COPY option is enabled, a nonempty
PUT that fits completely in one 128-byte reservation line can use
two direct authoritative leaf checks rather than the general range
scanner. The containment test avoids EA+size overflow. The first
acquire decides whether the copy needs the reservation lock; a fresh
second acquire after the copy detects a reservation published while
an initially unreserved line was being written. In the latter case
notify under the lock without recopying. Preserve issuer exclusion,
the lockguard call before either path, one copy, and the caller's
existing PUT publication, validation, diagnostics and completion.
The single-line notification has identical lock scope under either
existing batch-notify setting. Multi-line transfers, GETs, list
planning, the reservation bitmap, summary publication and all
general range scans are unchanged. The existing independent
PS3RECOMP_XRD664_SMALL_DMA=OFF override disables this path; the
consolidated profile inherits it. Rebuild only.

### Why not optimize the general scanner?

An initial two-leaf shortcut improved fixed short ranges but
regressed mixed-size empty/sparse-address-space workloads. A second
candidate that retained the coarse summary skip also had mixed-size
regressions. Neither is included. The unchanged authoritative
leaf API is used only at the single-line PUT call site.

### Validation and measurement

Clang 17 C17 ASan/UBSan (-O2 -Wall -Wextra -Werror -UNDEBUG)
and GCC at -O2: 462,336 full payload and ordered mock lock/copy/
notify comparisons against the previous single-line branches,
plus 132,096 containment guards. All nonempty sizes and offsets
within four representative lines (including the last 32-bit guest
line), null/flat/indexed/mismatched-summary bitmap publishers,
unrelated same-byte marks, preexisting marks, publication at copy
time and first bitmap publication. Issuer identity, notification
order, lock balance, and bytes outside the copied interval checked.

Separate C++20 ASan/UBSan and GCC fixtures using the original
bitmap header: 35,751,591 range comparisons against the scalar
oracle, 4,196,891 direct leaf comparisons, and 4,096 synchronized
two-mark publication rounds across leaf, subgroup and coarse-group
boundaries. The threaded case uses the existing production monotonic
bitmap publication primitives with release/acquire handshakes;
it does not exercise the production DMA lock or guest-memory races.
Standalone Release CMake/CTest registration passed both tests (2/2).
Exact tested helper, mock fixture, benchmark and concurrent fixture
blob hashes verified against the published files:
066161750e9fc520d176dea8761802246f74b097,
fc82f03ee9a8665c617eabf8d299c45d2d8a1ca5,
d07d1b53543010ed9339c33f0fc803d4e316a9c2,
024af7d547634fc8cf450877e7089a98ccc223dd.
The unchanged production bitmap header also matched its original
blob 1ba59e8f5067c26824607c0e6517ece323001479.

Pinned Intel Xeon Platinum 8573C logical CPU 2, Clang 17 -O3,
2,048 resident address/size pairs, one million modeled PUTs per
arm, seven alternating-order pairs. The previous uncoalesced path
and new specialization use the same constant-length copy helper,
real bitmap queries, an uncontended atomic mock lock, and mock
notification counting. Includes actual resident-buffer copies and
loop overhead; excludes live guest memory, lockguard, reservation
holder walks, real lock contention, environment lookup and the
optional multi-line coalescing/batch-notify paths.

| Bitmap pattern | PUT size | Previous ns/PUT | New ns/PUT | Reduction |
| --- | ---: | ---: | ---: | ---: |
| Empty | 16 B | 13.137 | 3.584 | 72.7% |
| Empty | 128 B | 13.115 | 4.398 | 66.5% |
| Empty | 1024 B | 22.304 | 23.197 | -4.0% |
| Empty | Mixed | 21.532 | 12.827 | 40.4% |
| Sparse | 16 B | 26.543 | 4.485 | 83.1% |
| Sparse | 128 B | 25.595 | 5.214 | 79.6% |
| Sparse | 1024 B | 75.856 | 75.184 | 0.9% |
| Sparse | Mixed | 41.406 | 27.152 | 34.4% |
| Dense | 16 B | 18.810 | 13.390 | 28.8% |
| Dense | 128 B | 18.810 | 12.842 | 31.7% |
| Dense | 1024 B | 58.356 | 57.537 | 1.4% |
| Dense | Mixed | 40.654 | 30.745 | 24.4% |

Mixed inputs select 16, 128 or 1024 bytes randomly. The empty
1024-byte arm regressed by 4.0% despite unchanged multi-line copy
logic, reflecting guard/code-layout and measurement effects;
no multi-line gain is claimed. No title-specific DMA size or
reservation distribution was available, so do not extrapolate to
gameplay. Reproduction:

```sh
clang -std=c17 -O2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_dma_single_put.c -o /tmp/test_put
/tmp/test_put
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined -pthread tests/test_spu_coh_leaf_publication.cpp -o /tmp/test_leaf
/tmp/test_leaf
clang -std=c17 -O3 -Wall -Wextra -Werror tests/bench_spu_dma_single_put.c -o /tmp/bench_put
taskset -c 2 /tmp/bench_put
```

Full direct Git checkout still fails DNS; integration in spu_dma.h
and the full-project test registrations were source-reviewed.
No native Windows build, live DMA/real-lock replay, AMD timing,
title capture or gameplay FPS measurement. Keep the PR draft.


## Follow-up: full-range AVX2 FA/FS fallback (Dec 14)

Keep the previous widened-double FA/FS fast path and all its exact
admission checks. Replace only its existing cold fixup when any lane
is rejected. All four lanes are recomputed by the exact fixed-point
helper; the already-valid lanes must reproduce their fast-path bits.
FS uses the same negated second operand as the previous fixup.
The helper sorts magnitudes, aligns the smaller significand as a
signed 32-bit fixed-point value with six extra bits, and uses
arithmetic right shift to retain any borrow from discarded low bits.
At exponent gaps <= 6 alignment is exact. At larger gaps the magnitude
can normalize left by at most one bit, so flooring at the fixed-point
unit cannot change final truncation. The two significands plus carry
fit below 2^31. For the normalization count, convert an exactly
representable integer (at most 24 significant bits) to IEEE single;
keep the original magnitude for the significand. This conversion is
exact in every rounding mode. Exponent-zero inputs, cancellation,
underflow, exponent-255 extended range, and signed saturation retain
the scalar reference behavior. No approximate FP arithmetic on
guest encodings, FP-mode change, or new ISA requirement.

PS3RECOMP_XRD664_AVX2_FLOAT_ADD inherits the opt-in XRD profile.
Explicit OFF restores the old scalar fixup; baseline profile, SSE,
ARM and scalar builds are unchanged. Existing lifts need rebuild
only. No new title archive or frequency attribution available.

### Validation

Clang 17 C17 ASan/UBSan (-O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG)
and GCC 14.2 -O2: 272,431,104 differential lane comparisons per
build, both add and subtract, all exponent pairs and sign combinations
with selected boundary significands, 800,000 randomized vectors
including same-exponent and near-cancellation pairs. Eight MXCSR
rounding/FTZ/DAZ combinations. Direct exact helper compared to the
scalar integer reference, copied previous AVX2 path with scalar
fast attempt/fallback, and modeled hybrid path. MXCSR including
sticky flags checked before and after every direct new-helper call.
11,351,296 vector-pair cases, two operations, four lanes, three
reference comparisons. Standalone Release CTest passed (1/1).
Real CMake policy test passed six configurations for nine SIMD
settings including override removal. Exact tested blobs:
helper ed91d67571c6481e10a4190f4f67e8a563b1057a;
fixture 6d9fe3052fb5aa68796b722b98418f44847f5b5d;
policy 4a653105648eca11e6f4ffe3bbc27fa027c7e8f3;
policy test 5e6b57af5a272554ce7a3a8d7826e82b4a9e77b9.

Also register a separate full-header fixture build
(SPU_ADD_PRODUCTION_WRAPPER) that compares the actual spu_fa/spu_fs
wrappers in addition to the isolated model; requires that the
production header select the new helper and does not include the
helper separately. Its full-project compilation/execution remains
unverified in this checkout-blocked environment.

### Measurement

Pinned Intel Xeon Platinum 8573C logical CPU 2, Clang 17 -O3,
256 resident vector pairs, two million iterations per arm, seven
alternating-order pairs. Independent throughput has four accumulators.
Dependent XOR-feedback uses the result in the next addition and can
create arbitrary exponents even for initially ordinary inputs.
A separate exponent-constrained feedback loop keeps its recurrent
operand at exponent 127. Results include all loop/feedback overhead;
the timed baseline and hybrid are copied arithmetic models, not
the full runtime wrappers or a title instruction distribution.

Final repeat medians in ns/four lanes:

| Input/loop | Old | Hybrid | Reduction |
| --- | ---: | ---: | ---: |
| Nearby normals, independent | 5.873 | 5.546 | 5.6% |
| Nearby normals/zeros, independent | 5.825 | 5.819 | 0.1% |
| Wide normal exponent spread, independent | 14.262 | 9.407 | 34.0% |
| Arbitrary bit patterns, independent | 23.891 | 11.025 | 53.9% |
| Nearby normals, XOR feedback | 23.979 | 16.359 | 31.8% |
| Nearby normals/zeros, XOR feedback | 22.377 | 15.771 | 29.5% |
| Wide normal exponent spread, XOR feedback | 27.273 | 15.589 | 42.8% |
| Arbitrary bit patterns, XOR feedback | 30.494 | 15.622 | 48.8% |
| Nearby normals, constrained feedback | 10.257 | 10.618 | -3.5% |
| Nearby normals/zeros, constrained feedback | 10.544 | 10.861 | -3.0% |

A preceding repeat with the same arithmetic gave 30.0%/52.7%
reductions on wide-normal/arbitrary independent inputs and
a 4.6% regression on the nearby-normal constrained chain.
Do not claim an ordinary-path improvement: its arithmetic is
unchanged, and code layout/compiler effects can still regress it.
The direct all-vector replacement was rejected after an earlier
benchmark regressed nearby-normal and nearby-normal/zero independent
throughput by 11.4% and 18.0%, respectively. Retain only the cold
fixup, with an independent OFF override for A/B title tests.

```sh
clang -std=c17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_avx2_float_add.c -o /tmp/test_add
/tmp/test_add
clang -std=c17 -O3 -mavx2 -Wall -Wextra -Werror -UNDEBUG -D_POSIX_C_SOURCE=200809L -DSPU_ADD_BENCH tests/test_spu_avx2_float_add.c -o /tmp/bench_add
taskset -c 2 /tmp/bench_add
python tools/test_xrd_lane_cmake.py
```

Direct Git checkout remains DNS-blocked. Full-header integration and
project test registrations source-reviewed only; wrapper fixture,
native Windows build, AMD timing, actual lifted job replay and
gameplay FPS remain unverified. Keep draft; no title speedup inferred.


## Follow-up: production-header profile regression matrix (Dec 14)

The isolated SIMD fixtures are not a substitute for compiling the
actual public wrappers with all inherited options at once. Add
a standalone CMake project under tests/xrd_spu_profile, also
registered by PS3RECOMP_BUILD_TESTS. It compiles the existing
production-header float-rounding, estimate/conversion and x86
integer regressions as separate scalar, SSE2, SSE4.1 and AVX2
translation units. Extend the integer regression for the added
halfword, extended carry/borrow, bit-gather/mask, quadword bit
and insertion-control wrappers; extend the four-rounding-mode
regression for the exact float comparisons. The compile gate
checks actual selected helper-header guards, including scalar and
explicit feature-OFF builds. Each ISA-specific body is behind a
separately compiled baseline CPU-checking launcher with no IPO.
No new production ISA flags or runtime optimization: the existing
12 SPU option-to-definition pairs are moved verbatim into a shared
CMake function and consumed by both the runtime and the tests.
The user can configure either XRD ON or OFF without a game build.
No disabled repository workflows were re-enabled.

### Executed validation

The previous commit's FA/FS wrapper has now been tested beyond
the copied wrapper model. Extracted the exact common AVX2
conversion/admission code, conditional FA fixup and public FA/FS
wrappers from production spu_helpers.h at 9a4c3db. The extracted
4,112-byte source has Git blob-format hash
4bed9648af4b3468a5c47aeb5c4189ea59ef6145, verified against the
connector source. Compiled this source with the production u128
layout, the exact helper ed91d67571c6481e10a4190f4f67e8a563b1057a
and fixture 6d9fe3052fb5aa68796b722b98418f44847f5b5d, with
SPU_AVX2_FLOAT_ADD=1 and SPU_ADD_PRODUCTION_WRAPPER=1.
Clang 17 -O2 -mavx2 -Wall -Wextra -Werror -UNDEBUG ASan/UBSan:
363,241,472 differential lane comparisons passed, including the
actual extracted wrapper result, four rounding modes and FTZ/DAZ
settings. This tests the exact FA/FS wrapper source, but not the
complete production header or the full project.

The updated Python CMake test ran 52 configure/reconfigure cases,
checking all 12 original option-to-definition pairs, inherited
ON/OFF, every independent OFF override and ON override, override
removal and legacy-profile isolation. All passed. The new
standalone CMake/launcher wiring was built and run in Release
with Clang 17 and GCC 14.2 using explicitly mocked test bodies
and mocked header guards: 9/9 ON and 7/7 OFF for each compiler
(32 smoke runs total). These smoke tests prove the wiring, not
the real wrapper arithmetic or availability-skip path on an older
host. The exact tested policy, CMake project, launcher, gate and
Python fixture blob hashes match:
8300e9ce72c992a4d5254ebbb017755a3b5de59e,
5a747ddd1fbd7c82ee23e9f7b402140bda111a7b,
9935ff4ca0415ac073bbbf7c30e53eb3d2813e84,
300d3c7d06ab13cc37d4c582690b1fd475c39143,
2d345fc58f4cf2bf6ea8d8e0cac4990c46e60a86.
Existing production-source test extensions and root CMake
registration were source-reviewed, not compiled here. Direct Git
checkout and raw GitHub access remain DNS-blocked, and there were
no CI runs at the starting head. The full real-header matrix
requires a complete checkout; instructions in
XRD664_BUILD_PROFILE.md. Windows integration, actual job replay,
title profiling and FPS remain unverified. No new performance
claim; keep the PR draft.


## Follow-up: strict real-header regression execution (Dec 14)

Add tools/run_xrd_spu_profile.py as the reproducible ON/OFF driver
for the production-header matrix from 17684f5. A dedicated fresh
output directory avoids inherited cached overrides. Reconfigure
the same build ON -> OFF, explicitly setting the legacy-only
profile OFF. Retain the two JUnit reports and check exact test names
and counts (9 ON, 7 OFF). Missing, extra, duplicate, failed, disabled
or unexpected skipped tests fail closed; explicit CPU admission
skips are permitted only with the local --allow-isa-skips flag.
Attempt the baseline even after an ON failure. No changes to
production arithmetic, feature defaults, compiler options or ISA
selection.

Local validation: seven report-gate unittests passed, including
malformed XML, missing/extra/duplicate tests, failure/not-run,
strict versus explicit ISA skip handling and OFF continuation after
ON fails. A real CTest return-77 skip report confirmed the parser's
expected representation. The existing 52-configure CMake policy
test passed again. The exact new runner executed both profiles in
the earlier explicitly mocked standalone CMake tree on GCC 14.2
and Clang 17: 9 ON + 7 OFF test executions per compiler, 32 total.
The nonempty-output guard also rejected reuse. These are runner
and report-gate checks, not new production arithmetic results.

Add a narrowly scoped GitHub Actions workflow for pushes to the
existing PR #63 branch, plus manual dispatch, with the existing
repository checkout pin and read-only contents permission. The
Linux jobs run the actual GCC/Clang production headers, not mocks,
and reject any skipped test. No existing disabled platform workflow
is re-enabled. YAML parsed locally, branch scope and compiler matrix
checked. Exact tested source blobs:
8a5c985b4ba71985f0028178977a267a12891d42,
0c3d211e7fb68b133e767f9c5fe4019afbd27bef,
7b3f92eeeedb1427046d66b9db934175341c3a78.

Direct local Git checkout still fails DNS; this work does not
establish a real-header pass or native Windows build. Hosted CI
execution and results must be verified independently. Actual
SPURS replay, fresh CPU attribution, AMD performance and gameplay
FPS remain outstanding. No new optimization or FPS claim.


## Follow-up: signed halfword accumulate and explicit full-range FMA experiment (Dec 14)

MPYHHA now uses the already validated signed high-halfword product
(PMADDWD with the low halfword of RB masked out) and the existing
modulo-2^32 accumulation under SPU_X86_INTEGER_LANES. No new flag
or ISA requirement. MPYHHAU was tested with a similar unsigned
product construction but not retained: AVX2 median regressed
0.840 -> 0.898 ns/vector. The original unsigned helper remains.

The new explicit PS3RECOMP_XRD664_AVX2_FMA_EXTENDED option requires
SPU_AVX2_FMA_PACK in an existing AVX2 non-scalar TU without fast math.
It admits ordinary binary32 values and signed zero before conversion;
for any nonordinary input, construct all four exact binary64 values
from integer bits. Exponent zero maps to +0, exponent 255 is finite.
Every product has at most 48 significant bits and all nonzero
products and sums fit the binary64 exponent range. Reuse the existing
FMA pack and its rounded-boundary correction without modification.
If every lane has an exponent-zero multiplicand, the result is the
addend (with its exponent-zero lanes made +0). Preserve FMA/FMS/FNMS
sign selection and exact guest output bits. This is not a claim of
identical host FP sticky exception flags: the new path avoids treating
extended SPU encodings as host NaNs/Inf. MXCSR control bits tested.
The alternative is deliberately OFF even with XRD ON because ordinary
dependent chains sometimes regress. Separate opt-in for title A/B;
no forced ISA, generation change, scheduler or guest-memory change.

### Local validation

Clang 17 C17 ASan/UBSan and GCC 14.2 -O2, -mavx2,
-ffp-contract=off -frounding-math -UNDEBUG: 236,418,048
differential lane comparisons per build, covering every pair of
multiplicand exponents with eleven selected addend exponents,
selected fractions, cancellation/zero/extended cases, 100,000
randomized vectors per mode and eight MXCSR rounding/FTZ/DAZ
combinations. Compare the direct extended helper, new dispatch and
a copied previous packed AVX2 model to the existing integer
reference. The model uses SIMD argument ABI, not full production
wrapper call costs. Clang ASan/UBSan SSE4.1 and AVX2: 4,259,392
integer full-vector comparisons per ISA including signed accumulate,
with independent scalar arithmetic. The unchanged pack dependency
hash matches 772217ecaa1d9e3d8830157010c48c5accae2f4d. Exact tested
new header, fixture, integer header/fixture blobs:
b351f8b11fe8762fb4c9d97fed11e39b22abc858,
106c106d156395d23a65287e38e28835ccfe2658,
ea29ecbc09c7af5e1af102b21b18a80706deee62,
5fd7632f82ef53e33056d48704bb363cb43fac54.
Updated CMake policy test passed 58 real configure/reconfigure
configurations, including independent explicit ON and removal
under XRD ON and OFF. Workflow YAML parsed; new hosted real-header
wrapper step added alongside the unchanged default-profile matrix.
Local direct Git access still DNS-blocked. Native Windows build and
actual job replay/FPS remain outstanding; hosted CI must be checked.

### Isolated benchmark

Pinned Intel Xeon Platinum 8573C logical CPU 2, Clang 17 -O3,
256 resident vectors, seven alternating-order pairs. MPYHHA four
million operations per arm: SSE4.1 0.642 -> 0.489 ns/vector
(23.8% lower), AVX2 0.703 -> 0.635 (9.7% lower).

FMA two million iterations per arm, four independent accumulators
or a dependent feedback chain (previous result sign/fraction and
next input exponent). Previous model uses same pack and scalar
fixups, not the full production wrapper. Final medians in ns:

| Input pattern | Independent old | New | Dependent old | New |
| --- | ---: | ---: | ---: | ---: |
| Ordinary | 7.186 | 6.656 | 11.137 | 11.829 |
| One exceptional lane | 17.295 | 12.048 | 32.079 | 18.556 |
| Two exceptional lanes | 20.704 | 11.944 | 36.189 | 20.656 |
| Three exceptional lanes | 26.357 | 13.578 | 39.595 | 22.234 |
| Four exceptional lanes | 29.178 | 12.444 | 42.062 | 20.802 |
| Arbitrary bit patterns | 10.465 | 9.149 | 20.865 | 19.907 |
| All products exponent-zero | 21.333 | 4.519 | 36.965 | 3.999 |
| Ordinary with zero addends | 7.255 | 6.546 | 11.372 | 12.692 |

Exceptional lanes choose one operand with exponent 0 or 255;
zero-heavy pattern uses exponent-zero multiplicands. Ordinary
chains regressed 6.2% and 11.6% in the final repeat, despite
independent throughput gains. Tested cold-only alternatives,
single-invalid-lane specialization and a one-permute pack
alternative; none removed the performance tradeoff consistently.
Only the independent experiment is retained. No title distribution
or new per-image frequency evidence, no FPS claim.

```sh
clang -std=c17 -O2 -mavx2 -ffp-contract=off -frounding-math -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_avx2_fma_extended.c -o /tmp/test_ext -lm
/tmp/test_ext
clang -std=c17 -O3 -mavx2 -ffp-contract=off -frounding-math -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -DSPU_FMA_EXTENDED_BENCH tests/test_spu_avx2_fma_extended.c -o /tmp/bench_ext -lm
taskset -c 2 /tmp/bench_ext
```


## Follow-up: SIMD long SPURS reset-cache key matching (Dec 14)

The worker-private reset-plan cache recognizes equivalent input
geometry despite varying nonzero source EAs. Its original matcher
repeatedly decodes the big-endian size/address pair for every entry
of each candidate. In the opt-in PS3RECOMP_XRD664_RESET_SIMD_MATCH
build, the validated long-list path (16 or more input entries)
compares two entries at a time with SSE2 or four with existing
AVX2. Only the masked 15-bit input sizes matter when both source
addresses are nonzero and provably cannot wrap. In little-endian
raw bytes the size mask is 0xff7f0000 in every even dword. Check
the odd address dwords for zero and conservatively for a top
16-bit guest address field of 0xffff (including an OR-induced
false positive); then compare effective sizes. Every possible
wrap/zero-EA chunk falls back to the original scalar rule from
the first unprocessed entry. The scalar check still covers
cache entries with full 32-bit sizes, tails, short lists and
all invalid descriptor shapes. No vector access past the
validated complete input list. No new cache fields, cached
payloads or pointers, replacement/rejection semantics, staging
key, copy order, locking or LS clear policy change. The default
compiled path is unchanged. This optimization requires the
existing reset-range/plan-cache runtime switches and is bypassed
when write-watch reset succeeds; it is not a faster LS memset.
No re-lift and no forced ISA flags.

### Validation

Exact local production header and fixture blobs:
90fef812abd02fd6ad7174a36eed09980ea02059,
5dc43537915b7262ffa3013ed2220467232a326a.
The copied original cache, reset-plan and stage-plan dependencies
matched their repository hashes
78a7f2cb8f0fc52b373cb7ffd0fdde03e5810440,
dcb66d1edcc3d1cbee5b5bdaac762d11a674e4cd,
c3e2938e86111bac8ae4d4316f257862b92356b4.

Clang 17 C17 -O2 -Wall -Wextra -Werror -UNDEBUG ASan/UBSan:
1,223,770 exact matcher comparisons and 750,000 full cached-plan
comparisons per build with SSE2-only, AVX2, explicit feature OFF,
and a simulated non-SSE2 preprocessor fallback. GCC -O2 passed both
enabled ISA variants. Compare actual new matcher against the old
scalar rule and cache result/entire plan against the previous
cache and fresh uncached planner, including identical replacement
counts. Covers all legal descriptor list shapes, selected size
and EA extrema at every entry, exact end/wrap and skipped-entry
cases, input flags, 250,000 randomized descriptor pairs, invalid
counts, scalar-key mutations and one-byte-unaligned allocations
ending at the descriptor boundary. The simulated non-SSE2 path
is not an ARM host test. All 64 real CMake configure/reconfigure
cases for 14 mappings passed, including independent explicit
ON/OFF and removal. Root registration source-reviewed; local
direct Git checkout remains DNS-blocked. Added branch CI for the
actual production header using the existing separately compiled
baseline launchers and resolved runtime definitions, both SSE2
and AVX2; default nine/seven regression matrix retained.

### Measurement and rejected alternatives

Pinned Xeon Platinum 8573C logical CPU 2, Clang 17 -O3,
1,024 resident descriptors, 300,000 complete cached reset-plan
lookups per arm, seven alternating-order pairs. Identical old
and new wrapper signatures and cache structures; both perform
plan copies and miss planning. Medians ns/lookup, not gameplay:

| Input count / shape pattern | SSE2 old | New | AVX2 old | New |
| --- | ---: | ---: | ---: | ---: |
| 16, one layout / varying EAs | 50.900 | 28.108 | 55.333 | 20.372 |
| 24, one layout / varying EAs | 75.058 | 33.919 | 80.467 | 24.341 |
| 16, four randomly selected layouts | 66.451 | 35.117 | 81.137 | 33.024 |
| 24, four randomly selected layouts | 82.076 | 41.186 | 120.050 | 35.730 |
| 16, sixteen layouts / cache pressure | 76.694 | 81.305 | 80.970 | 89.620 |
| 24, sixteen layouts / cache pressure | 111.960 | 109.097 | 125.564 | 122.018 |

For repeated 16/24-entry geometry with varying EAs, the savings
are 44.8–54.8% on SSE2 and 63.2–69.8% on AVX2. The short-list
scalar path still shows guard/code-layout timing effects in some
arms (worst final short-list median regression 15.0%). The
16-layout 16-entry miss-heavy arm regressed 6.0% SSE2 and 10.7%
AVX2. Early candidates that canonicalized every list into a
new normalized key, used full-list memcmp before scalar comparison,
or applied MRU and SIMD to all lengths had additional mixed/miss
regressions. Retain only the independent long-list experiment,
OFF by default even with XRD ON. No workload distribution,
actual LS reset, Windows job replay or FPS gain established.

```sh
clang -std=c17 -O2 -mavx2 -DSPU_JOB_RESET_SIMD_MATCH=1 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_job_reset_match.c -o /tmp/test_reset_match
/tmp/test_reset_match
clang -std=c17 -O3 -mavx2 -DSPU_JOB_RESET_SIMD_MATCH=1 -D_POSIX_C_SOURCE=200809L -DSPU_RESET_MATCH_BENCH -Wall -Wextra -Werror -UNDEBUG tests/test_spu_job_reset_match.c -o /tmp/bench_reset_match
taskset -c 2 /tmp/bench_reset_match
python tools/test_xrd_lane_cmake.py
```

Native Windows integration, actual SPURS jobs and workload
frequency remain unverified. Keep the PR draft.


## Follow-up: cheaper DMA list run planning (Dec 14)

Hoist the contiguous-run page/LS/list/16 KiB bounds out of the per-entry
loop in the existing opt-in private-image GET/PUT list planner. Preserve
all prefix/result fields, descriptor read order, scalar fallback and
original caller-side VM/coherence/notification policy. No new flag or
re-lift. Clang and GCC ASan/UBSan each passed 634,441 complete planner
comparisons. Mixed contiguous lengths took 45.087 -> 31.090 ns/plan
(Clang) and 47.007 -> 25.107 ns/plan (GCC) on the pinned synthetic
host. See XRD664_DMA_AND_COMPILER_EXPERIMENTS.md for exact hashes,
rejection cases, detailed timings and reproduction. Full runtime,
actual DMA replay, Windows and gameplay remain unverified.
