# XRD664 critical-path follow-up (PR #57)

Base: merged PR #56, `fb967104`. Goal: recover any regression and move
toward 30 FPS. No XRD664 FPS improvement is established by this change.
Retain the existing Release build profile `PS3RECOMP_XRD_OPTIMIZE=ON`;
the new experiments remain explicit launch-time opt-ins. A fresh build
from the same generated title sources and toolchain is required for A/B.

## Changes on existing paths

- Windows lock sharding uses the exclusive SRW domain itself as the
  global lock; previously every global acquisition also took a second
  lock that could exclude no additional participant. The shared domain
  and per-line shard still serialize writers against registry mutation
  and SPU atomics. Watch count is only an unlocked rejection hint and is
  checked again under the domain. Cache the launch-time PUTLLC diagnostic
  setting. Non-sharded builds retain their previous lock implementation.
- Hoist repeated list DMA mode/private-image checks, retain dynamic
  commitment, reservation, diagnostic, overlay and publication checks.
  Resolve the fast-submit image once; only initialize masked-hash
  scratch when its mode is active.
- Specialize the two bounded dispatch shader upload windows; preserve
  register counts, program load pointer and dirty-generation writes.
  An overlapping source still uses a temporary snapshot. This does not
  change the synchronized guest FIFO publication requirement.
- Waiter-slot mask is maintained with list insertion/removal under the
  existing scheduler lock. Wait-priority selection walks the intersection
  of ready queues and nonempty waiter slots. Keep the exact ID/tag snapshot,
  queue generation, barrier and oldest-ready fairness predicates. This is
  not a complete per-ID/tag dependency index or a cross-queue dependency
  graph.

## Additional opt-in paths

| Setting | Scope and fallback |
| --- | --- |
| `SPU_MFC_PRIVATE_ENGINE=1` | A synchronous, unpublished SPURS manager job uses an engine scoped to the run, avoiding registry lookup and retirement. Self-identity prevents a copied context from borrowing it. No raw/published worker change; PC sampling retains registry visibility. |
| `SPU_LS_DIRECT_STAGE=1` | The synchronous ELF dispatcher stages into the caller-owned execution context's actual LS, preserving `ls == ls_store` and avoiding the two full-size copies. Existing jobchain staging was already direct. Persistent and shared task stores retain their existing copy/ownership path. |
| `SPU_INTERP_BLOCK_CACHE=1` + `SPU_INTERP_PURE_BLOCKS=1` | Compact integer-only block executor, exact live-word validation, same register helpers, one PC commit per validated block, original budget and scheduler boundaries. No arbitrary branch/channel/memory fusion or JIT. |
| `SPU_INTERP_SPARSE_PC=1` | Private unlifted jobs only: sample global diagnostic PC at instruction-budget boundaries and stop; architectural context PC is retained. Trace, statistics and PC-sampling modes keep detailed publication. This is not a fix for all existing diagnostic races. |
| `RSX_RAW_PLAN_CACHE=1` + `RSX_RAW_PLAN_VIEW=1` | D3D12 synchronous consumption of aligned immutable cached IDs/dense IDs; exact key/index input comparisons remain. Borrow only until the next cache mutation. No GPU lifetime extension. |
| `RSX_RAW_INDEX_SIMD=1` + `RSX_RAW_SHARED_BOUNDS=1` + `RSX_RAW_INDEX_FUSED=1` | Fused BE index decode and 20-bit min/max for eligible non-flat indexed triangle lists. AVX2 when compiled for AVX2, otherwise SSE2 or scalar. Existing capacity, topology and fallback predicates retained. |
| `RSX_RAW_UPLOAD_WATCH=1` + `PS3RECOMP_VM_WRITE_WATCH=1` | Reuse exact raw vertex packet payloads with valid per-range write stamps for ranges of at least 4 KiB. Arm before snapshot, verify after copy, audit first and every 16th clean range; disable trust across all slots on a clean-stamp mismatch. Dirty, untracked or failed ranges use the byte comparison. Exact plan, vertex/index IDs, cursor and fence-slot checks remain. |

The vertex write-watch experiment relies on the existing guest writer
notification/protection contract. Periodic audits do not prove that every
write is observed, and an untracked write could produce a stale draw before
an audit catches it. Do not enable it for release until writer coverage,
readbacks, protection changes, reset and fence reuse are verified on the
target. Page faults and arming may cost more than the comparisons saved.

## Validation performed

The local execution container could not resolve github.com and has no
full checkout. Connector-fetched complete standalone headers and fixtures
were copied locally and their Git blob hashes matched:

- Raw plan cache header `bec7f5ee8fd759c16ddf5584fea58063e36be350`,
  test `4455efecd6231fb9549bbe7b854387405a1e78d0`. GCC and Clang passed
  exact input, aligned borrowed views, copy isolation, capacity and eviction.
- Fused index header `45daa68c9807a93769b04da34c793d6473873606`,
  test `c8b0f0addb7ebe25052124584c102b1776c29ce2`. GCC and Clang each
  passed 16,384 comparisons in SSE2 and AVX2 builds (65,536 total),
  including scalar reference, SIMD, widths, unaligned source, varied tail,
  20-bit wrap and output canary.
- Compiler settings: `-std=c11 -O2 -Wall -Wextra -Werror
  -fsanitize=undefined -fno-sanitize-recover=all`, with `-msse2` or
  `-mavx2` for the fused test.

Added regression coverage for private engine ownership/copy rejection,
direct LS equivalence, long interpreter blocks with changed live words,
shader upload aliasing, and mock raw write-watch clean/dirty/audit failure.
Those integrated fixtures have not been executed here. The real scheduler,
Windows SRW locks, native title, page protection and GPU have not been
tested. No game benchmark or speedup is claimed.

## Integration and measurement gates

Run full CTest for both build profiles, including
`rsx_index_fused`, `rsx_shader_run`, `rsx_raw_upload_cache`,
`jq_wait_priority`, the existing raw-plan and MFC/ILS interpreter fixtures,
and the Windows reservation/watch tests. Stress registry and queue lifetime,
concurrent waiters, copied/reset contexts and nested jobs. Check graphics
debug layer and pixel equivalence, particularly write-watch false-clean
audits and persistent upload fence ownership.

First compare the new branch with PR #56 in the same warmed battle scene
with the same worker count, generated code, resolution and backend; leave
all new flags off. Compare the lock-sharding and two/three-frame overrides
separately. Then enable the new paths one at a time. Record actual
p50/p95/p99 frame time, audio continuity, `PERF=1` (including
`[PERF-RAWWATCH]`, `[PERF-RAWPLAN]`, `[PERF-GPU]` and fence waits),
and a separate `SPU_JOBPROF=5 SPU_JOBPHASE=1` capture. Keep CPU-time vs
wall-time attribution distinct. 14 FPS corresponds to about 71.4 ms/frame;
30 FPS requires 33.3 ms/frame. These experiments must demonstrate gains
against that budget rather than assume them.

Keep this PR draft pending integration and same-scene gameplay validation.

## Second optimization batch

The following work is also included in PR #57 (rather than a separate PR).
The original generation and runtime fallback paths remain available.

| Setting or existing option | Follow-up |
| --- | --- |
| Relift with `PS3RECOMP_SPU_LS_REGION=1` and `--forward-private-ls` | Keep remembered LS values across stores only when the stable base and nonzero, 16-byte-aligned modular displacement difference prove disjoint quadwords. Different bases, uncertain alignment, wrap aliases, base writes and existing private-LS gates stay conservative. |
| Relift with `PS3RECOMP_PPU_ICALL_SITES=1`; launch with `PPU_ICALL_SITE_CACHE=1` in an optimized build | Two registered targets per hashed call-site bucket, exact site/CTR and registry generation; preserve diagnostic, OPD and unresolved-target fallback plus the existing execution wrapper, recursion depth and trampoline handling. This is a guarded native-function-pointer dispatch, not a profile-guided direct-call inliner. |
| Relift with existing `PS3RECOMP_PPU_ADJACENT_MEMORY=1` | Extend the span-checked scalar runs to lfs/lfd/stfs/stfd with original conversion, order and per-store hooks; for adjacent VMX instructions sharing the exact indexed EA, reuse only that address after a context-alias check. Keep each original vector accessor; no widening, update forms, different indexed addresses, or guest-memory value forwarding. |
| Existing loop discovery / capture / verified-native replay | Admit canonical natural head-entry loops in addition to the earlier skipped-entry form, with the same pure-body validator, single backedge requirement and verified-capture gate. No XRD664 native kernel is installed and no arbitrary CFG or new arithmetic reassociation is permitted. |
| `SPU_DMA_BATCH_RESERVATION_NOTIFY=1` | On the fresh post-copy scan, batch newly found marked-line notifications under one global lock instead of locking per line. Ascending order, fresh bitmap checks and no duplicate guest writes. This may extend lock hold time and requires concurrency/latency testing. |
| `GCM_NV3089_SCALE_OFFSETS=1` with the existing row-copy route | Precompute unclamped horizontal byte offsets and specialize width per row for remaining linear MAIN/LOCAL 8/16/32-bit scaled cases. Retain the original per-pixel memory accessor order and values, including overlapping copies; this is not a direct guest-memory SIMD gather. |
| Existing `RSX_D3D12_PSO_RECENT_KEYS=1` | Improve the already-present eight-slot recent cache with move-to-front on hits, unique slot promotion and insertion on newly created pipelines. Continue exact current-entry key checks, not cached COM pointers. |
| Sampler heap base handles; optional `RSX_D3D12_SAMPLER_CHUNK_HASH=1` | Capture CPU/GPU descriptor base handles when each heap is created, and optionally hash 64-bit chunks on table misses. Exact byte comparison remains authoritative, including hash collisions. No change to persisted shader cache keys. |
| `AUDIO_MIX_SNAPSHOT=1` + `AUDIO_MIX_SNAPSHOT_RAMP=1` (8-channel support additionally needs `AUDIO_SURROUND_SIMD=1`) | Advance/clamp the exact gain sequence while holding the audio lock, then mix copied PCM and gains outside the lock. Preserve port order, ring consumption and diagnostic fallback. Cache the surround environment option once. |

### Follow-up validation

- Sampler table index/header (`f4e0519ed322fbb722bc0927a376870b55027f1a`) and fixture (`6ad376195dc915aaba80c1402bdca08209d9e576`): exact Git blob hashes verified. GCC and Clang each passed 262,144 lookup comparisons with forced hash collisions, plus chunk-hash alignment and byte-tail checks, with UBSan (same flags as above).
- PPU memory transform (`3fb28f5125ad236f16759150c0ac95f375a04caf`) and test (`9e22a926d5b6dc3d55565e906aee59909cf0c0c1`): exact Git blob hashes verified. Five Python emission tests passed using the extracted original PureGprLine class. This does not execute an actual lifted title.
- `tools/test_xrd664_followup_helpers.py` (`d01b48d72dda9af46e49b3c3cfdfbe5298f325e4`): exact fixture blob matched. With copied source excerpts for the four helpers, GCC and Clang each passed 1,024 scaled-blit access-order/overlap comparisons and 512 stereo/surround PCM comparisons, using `-std=c11 -O2 -UNDEBUG -ffp-contract=off`. This tests helper arithmetic and simulated guest memory, not the actual FIFO, audio lock, gain-state integration or GPU.
- Added SPU LS disjoint/alias and head-entry discovery tests, plus site-cache alternation, registration replacement and lifter-emission fixtures. Those integration fixtures were not run here.

Full checkout remains blocked by GitHub DNS in the local execution container.
Retain the draft merge gate. A real relift, complete Windows/Linux build,
coherency/registry stress, graphics readback, audio continuity and matched
XRD664 frame-time run are still required. Do not enable the entire
experimental set at once when diagnosing a regression.


## Third optimization batch

| Area / activation | Implementation and constraints |
| --- | --- |
| `SPU_JOB_RESOLVED_CACHE=1` | Cache resolved exact/raw-region dispatch tokens on lifetime-pinned immutable job images. New registry registrations invalidate tokens via the registry epoch; current metadata is read on hits, misses are not cached, and trace mode bypasses the cache. Registration must remain a setup/quiescent operation. |
| Existing `SPU_JOB_PLAN_CACHE=1` | Reuse reset geometry by effective list sizes, skipped entries and address-wrap validity; staging keys retain the actual list entries. Descriptor headers and unused tail bytes no longer prevent equivalent plans from hitting. Invalid descriptor shapes retain the exact original key. |
| Existing optimized reservation bitmap | Add a sticky byte-atomic 8 KiB subgroup summary within each 64 KiB coarse group. Publish coarse and subgroup marks before the leaf reservation bit. Keep the original flat fallback for other bitmap publishers and the original writer-side notification protocol. |
| `SPURS_JQ_IMAGE_ASSOC=1` | Four-way lookup within the existing 64-slot directory, under its resource lock. Pin before existing exact/watch validation; choose empty, then idle, then pinned victim slots. Reselect on publication to account for concurrent insertion. The default remains one-way. |
| DMA diagnostic outlining | Separate pre/trace/post diagnostics into cold helpers and cache diagnostic presence at launch. The original repeat watchdog, transfer state machine, policy trace, title repairs and WWS accounting retain their ordering. Launch-time diagnostic configuration remains the supported contract. |
| `spu_native_worker_pool.h` API | Explicit single-owner persistent pool (up to three background workers and caller). Synchronous completion, per-batch FP environment, partial-create/small-batch serial fallback, and explicit destruction. No automatic runtime activation: a verified independent native kernel and an owner are still needed. |
| `RSX_D3D12_DRAW_TEMPLATE=1` | Exact-key reuse of static draw fields and per-fragment texture-derived state. Resolve addresses and per-draw resource state live. Optional `RSX_D3D12_DRAW_TEMPLATE_AUDIT=1` recomputes each hit and disables reuse on disagreement. Requires stable renderer FP environment and live graphics parity testing. |
| `RSX_D3D12_TEX_SNAPSHOT_RECYCLE=1` | Retain sufficiently sized same-slot snapshot buffers, charge capacity to the memory budget, invalidate before capture, and release on failed capture or teardown. Decoding requires a valid logical snapshot. |
| `RSX_D3D12_EXACT_TEX_PICKER=1` + `RSX_D3D12_TEXTURE_PICKER=1` + `RSX_D3D12_INDEX_CACHE=1` | Allow the exact/mipmapped path to use the existing valid sorted index and slot picker, preserving authoritative exact byte comparison and fallback. |
| Existing `RSX_TEXTURE_WIDE_SIMD=1` | SSE2 4x2 Morton tiles for additional 8-bit, big-endian component and floating-point bit formats, including strict depth24 conversion. Require complete power-of-two tiles and retain scalar fallback for unsupported shapes. |

### Third-batch validation

Copied standalone fixture files and their dependencies were checked against the exact Git blob hashes at `fdbe87f`. GCC and Clang both ran with `-O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all` (C11; C++20 for the concurrent bitmap fixture, with required thread/math flags).

- Job reset/stage plan cache: 1,000 reset and 1,000 staging comparisons per compiler, plus geometry reuse and zero/wrap rejection.
- Associative SPURS directory: collision and pinned/idle image lifetime fixture passed on both compilers.
- Reservation bitmap: 8,912,896 exhaustive flat-range comparisons per compiler, plus hierarchical range/boundary cases and the existing 8-thread byte-marking test. This is not a full concurrent DMA/coherency integration test.
- Persistent worker pool: 640 repeated batches per compiler, alternating FP rounding modes, serial fallback, overlap rejection and teardown, on the POSIX implementation. Windows event handling remains untested.
- Exact snapshot buffer lifecycle: reuse, invalidation, failed capture and capacity accounting passed on both compilers.
- Morton tile decoder: 32,768 format comparisons per compiler (65,536 total), including unaligned source, strict depth conversion and output canaries.
- D3D12 static template source-field audit: matched 45 scalar inputs, 33 scalar outputs, 7 per-texture inputs and 5 per-texture outputs; confirmed dynamic address isolation. This was a structural source check equivalent to the committed Python checker, not an executed D3D12 draw.

The integrated dispatch-token, DMA diagnostic, SPURS queue, D3D12 slot-picker and draw-template paths are not validated by these standalone fixtures. Full checkout remains blocked by GitHub DNS; there are no CI results for this branch. No native kernel is installed, and no XRD664 FPS gain has been measured. Keep the PR draft and test changes individually before enabling combinations.
