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
| Selected compiler experiments | CMake P5_SPU_OPT_LEVEL=O3, P5_SPU_MTUNE=znver4 (only if compiler accepts it), P5_SPU_HOT_IMAGES=<prefix list or ALL>, P5_SPU_PGO and P5_SPU_LTO |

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
