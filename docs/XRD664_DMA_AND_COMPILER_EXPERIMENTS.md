# XRD664 DMA, code-generation and hot-build follow-up (same PR)

This follow-up covers the six additional optimization candidates, not a new PR.
Do not weaken SYNC_JOB, MFC tag/list semantics, atomic reservations or guest
barriers. No new XRD664 FPS result is claimed.

## Implemented experiments

| Path | How to test |
| --- | --- |
| Coherence-wake DMA polling | SPU_DMA_POLL_WAKE=1; keep SPU_DMA_REPEAT_LOG=100 for attribution |
| Compact normal DMA path | SPU_DMA_FAST_IMAGE=0x5009; SPU_DMA_FAST_STATS=1 counts accepted transfers; repeat other images separately |
| MFC setup fusion | Regenerate lifts with spu_lifter.py --fuse-mfc-setup |
| Local-store forwarding | Regenerate lifts with --forward-private-ls |
| Independent two-vector FMA | Regenerate lifts with --pair-fma; runtime SPU_PAIR_FMA=0 disables AVX-512 |
| Selected compiler experiments | CMake PS3RECOMP_OPTIMIZE=ON selects O3 on available default hot images; P5_SPU_OPT_LEVEL, P5_SPU_MTUNE, P5_SPU_HOT_IMAGES, P5_SPU_PGO and P5_SPU_LTO are advanced overrides |

The DMA poll change replaces only the existing 1 ms backoff request for small
ordinary single-line GETs; a coherent store is a wake hint, not proof of guest
predicate satisfaction. A write missed before registration or from an
uninstrumented producer still gets a timed retry. The original watchdog,
ordinary DMA and tag publication remain. Existing coherence marks are sticky,
so use this independently and measure extra store locking. This is not a
complete replacement of guest polling loops or a verified CRIWARE fix.

The compact path is deliberately image-selected (0x5000..0x5fff), ordinary
main RAM, synchronous exact GET/PUT, private host job LS. It reuses the same
coherent PUT routine, overlay notification, VM range check and PUT hook.
Unsupported operations, diagnostics, peer LS, atomics and exceptional
addresses retain the original path. New stats are cumulative counts/bytes,
not durations. Check actual fast-path hit rates and compare output data and
reservation notifications.

MFC setup fusion recognizes contiguous unique LSA/EAL/Size/Tag (optional EAH)
latches and retains the original command call. Fallback reproduces the
original channel writes; group/policy/interrupt contexts and CHHIST are
excluded. LS forwarding retains the first access and forwards a saved vector
to a proven identical-address load over at most four pure operations. It never
moves a store or crosses a label, branch, DMA/channel, trace, uncertain
address or base-register clobber. Raw, policy, group and diagnostic contexts
use the original load. This is bounded forwarding, not a full LS liveness
optimizer. FMA pairing accepts only adjacent independent operations of the
same kind; no reassociation or change to guest rounding. The targeted
AVX-512F implementation checks AVX2/AVX512F and OS XCR0 before entry; exceptional
lanes fall back to both original helpers. Unsupported compiler targets,
including current MSVC-front-end builds, retain the original helpers.
No extra ISA is required to run the paired generated code on a non-AVX512 host.

## Selective PGO

Defaults are unchanged. Select hot image prefixes or ALL. Flags apply to
matching lifted TUs only, prior to the existing build-cache transformations.
The actual generated title sources are required to use the lifter switches;
this PR does not manufacture or check in the missing generated sources.

For Clang with GNU-style compiler/link driver:

1. Configure Release with P5_SPU_PGO=GENERATE, P5_SPU_OPT_LEVEL=O3 and fixed
   SIMD/source settings; build and run representative battles, exploration,
   movies and menus with LLVM_PROFILE_FILE pointing to unique raw files
   (e.g. p5-%p.profraw).
2. Merge using the matching llvm-profdata merge -output=p5.profdata inputs...
3. Reconfigure same source/ISA/optimization options with P5_SPU_PGO=USE
   and P5_SPU_PGO_PROFILE=/absolute/path/p5.profdata. Rebuild and benchmark.

For GCC use P5_SPU_PGO_PROFILE=<directory> for GENERATE and USE, preserving
the exact build/object paths; missing profiles are errors. Do not mix
profiles from different game sources or ISA builds. P5_SPU_LTO=ON checks IPO
support, uses ThinLTO with Clang and LTO with GCC; incompatible AUTO+LTO
is rejected to preserve ISA dispatch boundaries. The MSVC-front-end build
supports Clang opt/tune flags only, not the PGO/LTO workflow until its link
driver is validated. No fast-math flags are added.

## Validation gates

CI exercises actual DMA fixtures, including notification before park, watch
removal, ordinary-copy eligibility, and original peer-LS behavior in both
modes. The region tests reject branch labels, provenance loss, gaps, address
clobbers and FMA dependencies. The rounding suite exercises paired arithmetic
and forced fallback over all four host rounding modes; unsupported hosts skip
the AVX512 target. The small CMake fixture checks selected vs unselected flags.

Reprofile the optimized SSE and AVX2 builds separately, compare same-scene
window FPS/draws, actual Present cadence, job statuses, movie/audio continuity,
and replay before enabling title-wide defaults. Raw PC counts are not CPU
percentages. Existing renderer architecture proposals (persistent descriptors,
shader watch epochs, REF publication, render-packet pipelining and GPU SPU
kernels) remain separate investigations; none are silently claimed here.


## Private GET list runs and targeted queue completion (follow-up)

Both paths are launch-time, default-off experiments. Evaluate each independently.

- `SPU_DMA_FAST_IMAGE=0x5009 SPU_DMA_LIST_RUNS=1`: allow contiguous ordinary GET list runs only for the explicitly selected private host-job context. Requires synchronized guest payload and no external LS readers during the list. Each run has 2-32 aligned, positive 16-byte-multiple entries, a combined size <= 16 KiB, one 64 KiB VM commitment-cache region, no wrap or remaining descriptor overlap. The scalar path still handles unsupported commands, stalls/acknowledgements, malformed entries, special mappings, and unproven ranges; PUT lists are never aggregated. Per-entry overlay notifications preserve original EA, LS address, length and order. The existing fast-image diagnostic guards apply; overlay dumps, EA/LSA watches, and ordinary fast-transfer stats also disable runs. `SPU_DMA_LIST_STATS=1` reports per-thread cumulative accepted runs, elements and bytes every 1024 accepted runs. It does not establish baseline list frequency or end-to-end benefit.
- `SPURS_JQ_TARGETED_WAKE=1`: per-waiter condition variables for tag snapshots and job-ID waits. All registration, retirement checks, notification and unlink use the existing pool mutex; only a matching retirement that satisfies the authoritative predicate signals a waiter. A slot generation guards opted-in waits against destroy/recreate. A job-ID wait whose slot lifetime changed returns invalid argument instead of following the new queue. Global joins, worker scheduling, producer capacity, synchronous CopyPush/SPU0 lease, barriers, and dispatch order remain on their existing paths. A failed CV setup falls back to the global wait. No queue sharding or wake-one worker changes.

Validation: the pure DMA planner and production POSIX completion-wait header (mock pending data, real pthread waits) passed GCC and Clang with address/undefined-behavior sanitizers. CI runs the DMA list and stall/resume integration fixture with batching off/on and fast-image selection absent, and Windows JQ sync/ordering/lease/service fixtures with targeted wake enabled. Full native/runtime CI and actual gameplay are not verified here. Keep these modes disabled by default until same-scene A/B and correctness checks. Compare one/two workers, completion wake counts, tag/queue waits, list run eligibility, audio holes, draw counts and frame intervals with diagnostics disabled for FPS. No measured speedup claimed.


## VMX permutation, overlay signature indexing, raw preparation and GPU upload heaps

Four independent experiments; all runtime fast paths default off.

- `SPU_OVERLAY_SIG_INDEX=1`: exact 16-byte open-addressed signatures, single-writer release publication and captured source count. First duplicate wins. GETs with an exact-EA registration still use the full registration-ordered matcher, including fixed-load fallthrough. Existing invalidation and overlay diagnostics precede discovery. Test the actual all-size runtime fixture in both modes.
- `-DPS3RECOMP_OPTIMIZE=ON` at CMake configuration (individual legacy override: `-DPS3RECOMP_PPU_VMX_NATIVE_PERMUTE=ON`) (manual build: `-DPPU_VMX_ENABLE_NATIVE_PERMUTE=1` and an SSSE3 or AArch64 NEON target). Regenerate lifted PPU code. The compiler target must support the selected ISA; the fallback is scalar if not. Guest control bytes use only their low five bits, and the destination may alias any operand. `PPU_VMX_FORCE_SCALAR` remains an A/B option. No blanket fast-math or other floating-point change.
- `RSX_RAW_PLAN_CACHE=1`: eight bounded CPU-only entries (<=256 KiB each; <=16384 output IDs) retain the complete preparation plan, rebased IDs and dense ID list. First implementation is LOCAL attributes and LOCAL index buffers only, no restart or immediate indices. The local address base, exact state/format/constants, capacity and mode are keyed. The exact input index bytes are snapshotted before decoding, so changes invalidate hits. MAIN mappings and larger draws use the original path. Vertex payload bytes still pass the existing upload validation; no GPU allocation offsets are cached here. `[PERF-RAWPLAN]` reports hits/eligible attempts under the existing performance logging.
- `RSX_GPU_UPLOAD_HEAPS=1` tries device-local mapped GPU upload heaps for VP/FP constants; add `RSX_GPU_UPLOAD_VERTEX=1` for VP geometry. CMake probes modern D3D12 SDK types, and manually configured builds may define `PS3RECOMP_D3D12_GPU_UPLOAD=1` only with those headers. Driver OPTIONS16 support and a DXGI local-budget query are required. The initial allocation cap is one eighth of available budget, consumed only on success. Map or allocation failure reverts to ordinary UPLOAD heaps. The GPU_UPLOAD route retains GENERIC_READ, persistent mapping and existing parity/fences; VP buffers are unmapped/released after the existing GPU drain during shutdown. No extra staging copies. This is a conservative initial cap, not a residency guarantee; CPU reads/reordering of mapped vertices can regress, so vertex placement is independently opt-in. See [Microsoft's GPU upload heap specification](https://microsoft.github.io/DirectX-Specs/d3d/D3D12GPUUploadHeaps.html).

Validation: the exact standalone headers and tests for VMX scalar/SSSE3, signature collisions/precedence/publication, raw-plan snapshot/key/eviction logic, and GPU-upload budget/fallback policy passed local GCC and Clang with ASan/UBSan. The full runtime checkout, generated PPU integration, NEON, native D3D12 SDK/device execution, rendering parity, and XRD664 performance were not verified in this environment. These modes must be tested separately against the same warmed scene before changing defaults. GPU upload policy tests use mock allocation outcomes, not a GPU.


## Upstream hot-path follow-ups (Dec 2)

Adapted upstream [#888](https://github.com/sp00nznet/ps3recomp/pull/888),
[#841](https://github.com/sp00nznet/ps3recomp/pull/841),
[#872](https://github.com/sp00nznet/ps3recomp/pull/872),
[#894](https://github.com/sp00nznet/ps3recomp/pull/894),
[#899](https://github.com/sp00nznet/ps3recomp/pull/899) and
[#889](https://github.com/sp00nznet/ps3recomp/pull/889) (MatRanc,
MaChInEgUn3, petralithic and DriifterSelf).

- The grouped `-DPS3RECOMP_OPTIMIZE=ON` includes SPU drain fast return (legacy override `PS3RECOMP_SPU_DRAIN_FAST_RETURN`): skips only matched
  ordinary returns below the existing depth-history threshold. Other
  trampoline work, initialization, IRQ handling and guard trips stay unchanged.
- `-DPS3RECOMP_SPU_LS_PROBES=OFF` in generated project template (or define
  `SPU_LS_PROBES=0` on generated SPU TUs): removes quadword load/store
  diagnostic calls. Do not use for LS/SMC/WWS diagnosis. Runtime probes remain unchanged; private LS forwarding respects the selected
  translation unit's probe configuration.
- Cache four launch-only sync diagnostic switches using existing ps3_env_once.
- `PS3RECOMP_SPU_SIGNAL_POLL_MS=2` optionally shortens the WAIT_SIGNAL
  fallback timeout (1..1000, default 1000 to preserve polling overhead).
  The latched bit remains authoritative. Diagnostic drain/log elapsed time
  uses wall time, not the number of timeouts.
- Rate-limit the two remaining unconditional SPURS signal/idle log sites.
- The grouped CPU profile includes deferred lockline timing on POSIX (legacy override `PS3RECOMP_SPU_LOCKLINE_DEFER_CLOCK`): retry 16, 32, 64
  pause/yield iterations before starting the original timed spin. No Windows
  lock change. The short initial retry period adds to the 20us budget.

These are source adaptations, not native integration results. Rebuild and
run the existing direct/drain, taskset wake, coherency, event, condition and
LS diagnostic fixtures in both modes; verify rendering and audio in XRD664.


### Image-qualified SPU registry index (inspired by upstream #891)

`SPU_REGISTRY_IMAGE_INDEX=1` adds a bounded 2 MiB open-addressed table of
first registration indices, keyed by the full address and signed image ID
(including 0x5009). For a nonzero image, compare exact and image-zero wildcard
indices and choose the earliest, rather than unconditionally preferring the
exact match. Any-image queries retain the original address walk. This changes
only the underlying registry lookup on cache misses; resident-span authority,
byte verification, relocation, cross-image diagnostics, memoization and
generation invalidation remain in their existing callers. No new registry
writer concurrency is assumed. Publication is release/acquire and lookup is
bounded by the captured registry count; a failed insert disables the index.

The exact standalone helper/test files passed GCC and Clang with ASan/UBSan:
50,000 differential queries against registration-order scans, including
duplicates, earlier/later wildcard entries, historical count snapshots and
large/negative image IDs. The actual interpreter handoff is added to CI with
the option enabled. Native integration and performance remain unverified.


### Vertex compaction and remapping (upstream #896, MatRanc)

- `RSX_VERTEX_COMPACT_BLOCKS=1`: adapt the upstream tiled attribute-major
  SSE4.1/NEON compaction and streaming helper for register-file renderers.
  Compile with the appropriate ISA target; other targets use its scalar
  block path. The original traversal stays default. The streaming helper
  is not automatically substituted into a caller that reads mapped memory.
- `PS3RECOMP_REMAP_FAST=1`, `PS3RECOMP_REMAP_DIRECT=1` or
  `PS3RECOMP_REMAP_FLAT=1`: upstream duplicate memo and same-base remap
  tables. The original remap is retained when all are unset. Removed
  upstream's ascending-list shortcut because the public occurrence map
  may be read even when every reference is unique. Rebuild users of the
  extended remap structure together.
- `RSX_LEGACY_VERTEX_SIMD=1`: independent SSE2 decoder for the legacy
  D3D12 prepared attribute fetch. The register-file decoder's half
  subnormal and signed-normalized formulas are not equivalent to legacy
  semantics, so keep separate exact-width decode, preserve the
  (s+0.5)/32767.5 formula, and fall back on half subnormals, packed CMP
  and unsupported types. No fast-math build support.
- Local GCC and Clang ASan/UBSan runs of the exact legacy SIMD header
  and test each passed 388236 bit comparisons and 4980 subnormal fallback
  cases, plus a forced-scalar build. The upstream compaction/remap port
  is source-checked; CI now covers block/stream parity and each remap
  mode, along with the new drain and signal settings. Native compilation
  and actual rendering, NEON execution, and XRD664 FPS are unverified.


Review follow-up: explicitly propagate the image-index switch through the
interpreter fixture's sanitized environment. Add real-registry high-ID,
wildcard precedence, exact-image and late-registration assertions in both
modes. Exercise the actual remap API against a first-use oracle (including
unique ascending and wrapped lists after earlier duplicate lists) and add
the LS-probe-disabled drain variant to CI. These integration runs are added,
not claimed to have executed locally. No whole scheduler or asynchronous
draw-skipping changes are included.


### Code review follow-up

- Replace split reciprocal arithmetic in the register-file SIMD compaction
  decoder with native vector division (SSE4.1 and AArch64 NEON), preserving
  scalar results under directed rounding. This may cost some throughput;
  the legacy D3D12 SSE2 path is unchanged. Do not use fast-math for parity.
- With `SPU_LS_PROBES=0`, private LS forwarding no longer depends on the
  shared probe gates having initialized to zero. It still requires a private
  host-job LS and disabled interrupts. Other translation units retain their
  probe configuration; no shared gate is overwritten.
- Check the WAIT_SIGNAL diagnostic elapsed-time deadline at every predicate
  recheck, not only after timed-out waits. A real signal wins over the
  diagnostic drain, and the guest bit remains authoritative.
- Reject failed or incomplete generated VMX executions before comparing
  values. The generated native vperm fixture explicitly requires the native
  SSSE3/NEON selection macro; it cannot silently pass using scalar fallback.

Local GCC and Clang runs of the exact normalization helper/test, with
AddressSanitizer, UndefinedBehaviorSanitizer, rounding-math and contraction
disabled, each passed all 263168 bit comparisons (every UNORM8 and SNORM16
value across four rounding modes). CI additions exercise the runtime LS
forwarding guard in both probe builds, repeated unrelated wakeups during
a drain wait, VMX output failure controls and generated native permutation.
The full repository build, those runtime/generated integration tests, NEON
execution, and XRD664 performance are unverified locally. The Linux workflow
is configured for master/main pushes or manual dispatch, so a feature-branch
update alone does not establish a CI pass.


## Consolidated build options

The primary build switch is now `-DPS3RECOMP_OPTIMIZE=ON` (default OFF).
It groups the CPU runtime hot paths and beta selective O3/direct SSE
result construction. Both title ports and the generic template share the
same resolver. The eight individual runtime CPU toggles, old AVX2 boolean,
beta truncation and selective compiler defaults no longer populate separate
fresh-cache entries. Explicit existing settings are preserved as advanced
overrides, so use a fresh build directory to obtain the grouped defaults.
See [BUILDING.md](BUILDING.md#consolidated-cpu-optimization-profile) for the
mapping, migration rules and separate ISA/diagnostic/profiling controls.

Validation: seven focused CMake tests passed with GCC and Clang, exercising
fresh and repeated configure, legacy overrides, P5 baseline defaults,
simulated platform selection, ISA rejection, diagnostics scope, actual
selective source compilation and AUTO+LTO rejection. Full runtime/title
builds, Windows-specific behavior and gameplay remain unverified.


## Grouped runtime switches

Prefer the following launch settings over specifying each experimental flag
separately. They only supply values for unset legacy flags; an explicitly
provided old value, including 0, still wins. Unset/invalid group values
preserve previous defaults. Set all variables before title startup.
P5's automatic reviewed defaults respect explicit group settings.

| Group | Members / behavior |
| --- | --- |
| `RSX_REMAP=HASH/FAST/DIRECT/FLAT/AUTO` | AUTO tries flat then direct, with the recent duplicate memo on the hash fallback. HASH (or OFF) selects the baseline. |
| `RSX_VERTEX_SIMD=1` | Raw index decode and primitive expansion, legacy vertex SIMD, register-file block compaction. Existing ISA checks and distinct conversion semantics stay. |
| `RSX_RAW_CACHE=1` | Raw upload reuse, associativity, persistent reuse and local-memory CPU plan cache. Capacity remains separately tunable. |
| `RSX_RAW_DRAW_BATCH=1` | Raw coalescing, preflight and pair coalescing. Original draw/diagnostic guards remain. |
| `RSX_FP_CACHE=1` | Fragment metadata associativity, partial refresh, lazy constants, dirty mask and D3D12 constant reuse. |
| `RSX_D3D12_DESCRIPTOR_CACHE=1` | Sampler key/recent/table indexes plus SRV batch, sparse reset, table index and pinset. |
| `RSX_GPU_UPLOAD=OFF/CONSTANTS/ALL` | OFF keeps system-memory uploads; CONSTANTS tries GPU upload heaps for constants; ALL additionally tries vertices. Still requires budget, SDK and driver support. |
| `SPURS_JQ_IMAGE_CACHE=1` | Immutable image sharing, idle retention and shared fingerprints. |
| `SPURS_JQ_WAKE_OPT=1` | Selective worker wakes and predicate-targeted completion wakes. Worker count and dispatch order remain separate. |
| `SPURS_JQ_DESCRIPTOR_MODE=LEGACY/RECYCLE/ARENA` | RECYCLE uses descriptor allocation/release hints; ARENA also enables the precommitted arena, with its original guest-EA/charge tradeoff. |
| `SPU_JOB_STAGING=1` | Proven-range and tail reset skipping plus coalesced input staging. |
| `SPU_MFC_CACHE=1` | Detached MFC slot recycling and generation-validated last-engine lookup. |
| `SPU_LOOKUP_OPT=1` | Composite image registry, overlay signature index, associative dispatch cache and overlay-first memo. Does not select a different resolver or enable negative caching. |

Boolean group value 0 disables its members unless individually overridden.
For example, `RSX_REMAP=AUTO PS3RECOMP_REMAP_FLAT=0` retains direct and
memo paths without the flat table. Existing individual values continue to
work. The exact mapping lives in `include/ps3emu/ps3_opt_env.h`.

The explicitly selected `SPU_DMA_FAST_IMAGE=0x5009` now also enables
eligible GET list runs by default. Use `SPU_DMA_LIST_RUNS=0` to retain
the former ordinary-transfer-only experiment. No image is selected
automatically. All private-context, bounds, overlay, commitment and
diagnostic guards remain. This is the only activation-default change
for a previously supplied legacy fast-path setting.

The standalone resolver test passed GCC and Clang with ASan/UBSan,
and C++ builds with G++ and Clang++. It covers all 44 mappings, every
enum mode, invalid and absent groups, explicit 0/empty/custom values
and unrelated flags. CI adds group-mode vertex, fragment metadata,
JobQueue and DMA fallback fixture invocations plus P5 default-precedence
assertions. Full native integration and gameplay performance are unverified.


### Lifter and capture-loop selection

Use `tools/spu_lifter.py --optimize` for all four guarded lifting transforms
(float/GPR regions, MFC fusion, private LS forwarding and FMA pairing).
The existing individual positive flags remain valid; individual
`--no-...` overrides work with the group in either argument order.
The original tracing restrictions, proof checks, runtime fallbacks and
region-length tuning are unchanged. Regenerate lifted code to use it.

On beta use `-DP5_SPU_GEOMETRY_LOOP_MODE=CAPTURE` (or NATIVE/OFF) for both
main40 geometry loops. The two legacy per-loop variables still override the
common mode, and are not newly populated in the cache. Remove old cache
entries explicitly or configure a fresh directory to follow the common mode.
This does not opt into any previously unselected loop by default.

Both beta and retail now accept `-DP5_SPU_VERIFIED_LOOP_MANIFEST=loops.json`.
Retail's ten legacy individual loop/replay options remain accepted and are
advanced when supplied, but no longer populate a fresh cache. Do not request
both an active legacy retail loop and the manifest. Each manifest entry
still requires its exact source, SHA256, function, start/entry/exit PCs,
image and mode, and NATIVE requires real replay captures with a fixed ISA.
An optional string `compiler` selects the replay compiler. The retail
manifest uses the existing retail replay flags; beta retains its own
fixed-ISA and truncation flags.

The new CLI policy and CMake loop-option fixtures each passed two local
tests (including reconfigure, precedence, invalid modes and conflicts).
The manifest source transformation and full native builds remain unverified.
Whole-port IPO/PGO and selected-image compiler tuning remain independent
because their scopes, profile artifacts and compatibility checks differ.


Review follow-up: the fragment metadata and allocator integration fixtures
now use the same effective setting resolver as their runtime code instead
of interpreting absent legacy variables as disabled. CI includes the
grouped descriptor arena and an explicit fragment-associativity override.
These are scheduled integration checks, not local native test results.


## Follow-up: hoist DMA list run limits (Dec 14, PR #63)

The existing private-image contiguous GET/PUT list planner now validates
the first entry as before, then computes the maximum safe contiguous prefix
once: the minimum of 16 KiB, bytes left in the same 64 KiB commitment-cache
region, bytes left in LS, and (if the destination is before the list) bytes
before the descriptor list begins. Ordinary guest RAM bounds are preserved:
the first EA is validated in [0x10000,0x10000000), and that range ends on a
64 KiB boundary. A later entry must have a nonzero 16-byte-aligned size no
larger than the remaining limit and an EA exactly equal to the first EA
plus the accepted byte count. This implies the previous per-entry EA
alignment, ordinary RAM, maximum size and same-page checks. Keep the
32-entry cap, first invalid entry termination, partial-prefix result fields
(including zero or one accepted entries), and initial no-overlap admission.
No descriptor prefetch or read past the first failed entry. Existing callers
use separate stack-owned result structures and private job LS.

Only the pure planner changed. The existing selected-image opt-in,
diagnostics checks, dynamic VM commitment validation, reservation checks,
GET overlay callbacks, PUT publications, list stall handling and scalar
fallback remain at their original call sites. There is no new flag or
default activation, no change to DMA payload copies, no re-lift or
additional ISA requirement.

### Local validation

The exact previous planner header has Git blob hash
5837a20862c93298de5c279874e8b832f801579e. Compare the actual new header
against its original planner body using sentinel-initialized full result
structures and matching return values. Clang 17 and GCC 14.2 C17
-O2 -Wall -Wextra -Werror -UNDEBUG ASan/UBSan passed 634,441
complete planner comparisons per compiler (309,396 accepted runs,
27,308 one-entry prefixes). Includes 500,000 randomized list cases,
oversized counts, unaligned descriptors, reserved/stall/zero sizes,
invalid EAs, 64 KiB and ordinary RAM boundaries, LS/list overlap,
0..40 entries, the 16 KiB/32-entry caps and exact allocation-end
descriptors. Original fixed-case fixture also passed under Clang
ASan/UBSan; its exact blob is 0b7bb751292c0305b441ba3714ccf59232614cfe.
New tested header and fixture blobs:
5c5aa9bbfc71a9994b19f696291a0bf111cc4e75,
7b1d08f3c712f95da8cef7a4a25c22d8106238be.
Both fixtures are now registered in the root test configuration and
the branch-scoped hosted regression workflow. Local full checkout still
fails DNS; root integration has been source-reviewed, not built here.

### Isolated planner timings

Pinned Intel Xeon Platinum 8573C logical CPU 2, Clang 17/GCC 14.2
-O3, 512 resident descriptor lists, one million planner calls per
timed arm, seven alternating-order pairs. Each row measures the
same planner input sequences, with complete result equality established
by the differential test. Fully contiguous runs have random aligned
16..128-byte entries and page-aligned first EAs. The mixed-length row
randomly chooses 2, 4, 8, 16 or 32 entries. Time includes the planner
and the loop/checksum overhead, but no payload copy, VM query, hook,
scheduler or lock. Final repeat Clang and GCC medians, ns/plan:

| Contiguous entries | Clang old | Clang new | GCC old | GCC new |
| --- | ---: | ---: | ---: | ---: |
| 2 | 14.999 | 13.319 | 12.884 | 9.466 |
| 4 | 22.705 | 16.704 | 21.626 | 13.843 |
| 8 | 31.914 | 24.377 | 40.390 | 17.517 |
| 16 | 59.998 | 40.329 | 62.773 | 32.759 |
| 32 | 106.511 | 70.948 | 102.670 | 56.507 |
| Mixed | 45.087 | 31.090 | 47.007 | 25.107 |

Mixed-length rejection scenarios (same input length distribution):

| Pattern | Clang old | Clang new | GCC old | GCC new |
| --- | ---: | ---: | ---: | ---: |
| Discontinuous second EA | 14.401 | 13.676 | 11.080 | 9.777 |
| Discontinuous middle EA | 30.029 | 23.547 | 32.934 | 17.408 |
| First entry stalled | 7.963 | 6.836 | 5.459 | 4.272 |
| Zero size at varying entry | 24.533 | 19.213 | 22.824 | 16.183 |

All 30 final-repeat Clang and GCC benchmark scenarios improved;
an initial Clang two-entry varying-zero case regressed 0.4%, so
do not infer universal improvements from nanosecond timing noise.
This is a planner-only win (mixed contiguous lists about 31.0% and
46.6% lower time respectively), not an MFC transfer or title FPS
measurement. Actual selected-image eligibility and list lengths in
XRD664 remain unmeasured. Native Windows and job replay remain unverified.

```sh
clang -std=c17 -O2 -Wall -Wextra -Werror -UNDEBUG -fsanitize=address,undefined tests/test_spu_dma_list_limits.c -o /tmp/test_list
/tmp/test_list
clang -std=c17 -O3 -Wall -Wextra -Werror -UNDEBUG -D_POSIX_C_SOURCE=200809L -DSPU_LIST_LIMITS_BENCH tests/test_spu_dma_list_limits.c -o /tmp/bench_list
taskset -c 2 /tmp/bench_list
```
