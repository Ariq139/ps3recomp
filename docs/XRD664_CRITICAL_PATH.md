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
