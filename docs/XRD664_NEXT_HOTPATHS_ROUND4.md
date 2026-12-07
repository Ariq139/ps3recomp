# XRD664 hot-path experiments, round four (PR #56)

Keep the existing master build profile and use a fresh Release build with
`-DPS3RECOMP_XRD_OPTIMIZE=ON`. New runtime and generation-time switches
are explicit opt-ins. These are bounded experiments, not measured wins.

| Area | Switch and scope |
|---|---|
| SPURS worker wake | `SPURS_JQ_WORKER_WAKE=1`: Windows per-worker condition variables, eligible idle-lane selection and baton pass; all parked workers notified on shutdown. POSIX retains the original notification path. |
| SPURS producer wake | `SPURS_JQ_PRODUCER_WAKE=1`: Windows queue-specific producer notifications; original predicates and lifecycle lock retained. POSIX fallback unchanged. |
| SPURS allocation | `SPURS_JQ_WORKER_MAILBOX=1` with `SPURS_JQ_ALLOC_RECYCLE=1`: bounded atomic per-worker small size-class recycle mailboxes, no shared-image retirement bypass. Fall back to the existing allocator/recycler. |
| SPURS scheduling | `SPURS_JQ_WAIT_PRIORITY=1` with `SPURS_JQ_DISPATCH_HEADS=1`, `SPURS_JQ_READY_HEADS=1`, `SPURS_JQ_TARGETED_WAKE=1`: prefer eligible queue heads needed by current ID/tag-snapshot waiters; alternate preferred and oldest-ready dispatch. No relaxation of existing barrier/eligibility predicates. This is not a complete cross-queue dependency graph. |
| SPU leaf drain | Generation-time `PS3RECOMP_SPU_LEAF_DRAIN=1` with `PS3RECOMP_SPU_INLINE_LEAVES=1`: inline the existing no-transfer fast-return case when `PS3RECOMP_SPU_DRAIN_FAST_RETURN` is compiled; retain depth, return and overlay brackets and slow drain fallback. |
| SPU LS forwarding | Generation-time `PS3RECOMP_SPU_LS_REGION=1` with `--forward-private-ls`: up to 32 proven straight-line instructions, multiple remembered addresses, preserve first reads and every store; invalidate all facts on stores and affected facts on base-register writes; original sequence for ineligible contexts. |
| PPU memory runs | Generation-time `PS3RECOMP_PPU_ADJACENT_MEMORY=1`: 2–8 adjacent lwz/ld/stw/std operations with identical base and width, original access order and atomic word size, dynamic reservation/watch checks and scalar fallback. No patched instructions or interior entry labels. |
| GCM scaling | `GCM_NV3089_BULK_ROW=1` with `GCM_NV3089_SIMD_SCALE=1`: bulk-publish staged rows for the existing eligible disjoint linear local-to-local scale path. Require synchronized guest surface access; active reservations/diagnostic write ranges retain per-pixel stores. |
| D3D12 VP constants | `RSX_D3D12_VP_CONSTANT_GENERATION=1` with `RSX_SPLIT_VP_SNAPSHOT=1`: tracked serialized FIFO bank, exact dirty-chunk comparison and periodic full-bank audit; other sources fall back. |
| D3D12 FP metadata | `RSX_D3D12_FP_WATCH=1` with `PS3RECOMP_VM_WRITE_WATCH=1`: validated programs of at least 512 bytes, clean watch epoch and periodic byte audit; invalidation/rearm and mismatch fallback. |
| D3D12 PSO lookup | `RSX_D3D12_PSO_INPUT_MATCH=1`: compare the last live entry against the authoritative key inputs before materializing the full key. Misses use the ordinary cache. Shader input derivation is still required. |
| D3D12 shader prewarm | `RSX_D3D12_FP_PARALLEL_PREWARM=1`: look ahead at most 64 records, capture up to eight distinct final specialized FP HLSL strings, compile pairs using the existing worker helper, exact-source reuse only. PSO creation and cache publication remain on the renderer thread. Not general parallel guest-PSO construction. |
| D3D12 indirect draws | `RSX_D3D12_INDIRECT_DRAWS=1` with `RSX_D3D12_STATE_CACHE=1` and the FP watch above: at most 32 consecutive matching nonindexed VP triangle draws, exact recorded state/constant slots/descriptor owner, no surface sampling or flat shading, clean shader bytes, fence-owned argument upload. Otherwise ordinary draws. |
| Native SPU loops | Capture-only candidate discovery with the new script below. The existing release replay gate remains mandatory. No title-specific native loop is newly enabled. |

Regenerate lifted sources for generation-time options; changing only runtime
environment variables does not rewrite existing generated code.

## Native loop discovery and activation

Collect guest PC samples attributed to one exact lifted image and source
revision. The CSV input is `pc,samples` with aligned local-store PCs (decimal
or 0x hex), nonnegative sample counts. Supply the real runtime image ID and
the actual SHA256 of the generated TU.

```sh
python tools/discover_spu_loop_candidates.py --source path/to/spu_recomp.c \
  --source-sha256 ACTUAL_SHA256 --image-id ACTUAL_IMAGE_ID --samples pcs.csv
```

Output is a ranked CAPTURE_ONLY JSON report. Every reported candidate has
passed the existing pure-loop outliner's CAPTURE validation. Ranking uses
measured sample counts, not guessed fingerprints or instruction count. This
does not establish native equivalence. Use the existing
`tools/outline_spu_loop.py` CAPTURE mode with the reported function/start/entry/
exit and exact source hash. Only use release NATIVE after collecting real
matching captures and passing `--require-verified --verify-capture` replay.
No matching runtime replay capture was available during this round.

## Validation and limitations

Added targeted PPU adjacent-memory, SPU forwarding and capture-only discovery
fixtures. The three PPU generator fixture tests passed in an isolated local copy.
The module and fixture match committed Git blobs
`76569725292b2fcc268a67fb86abfcec427604cf` and
`d1867301eaf8af15ed55325a77548a9cb693a00d`; only the `PureGprLine`
class was copied from the otherwise unavailable dependency. This validates
emission and rejection cases, not generated native execution. The new SPU
forwarding fixture subsequently passed (see follow-up below); the discovery
fixture has not been executed here.

The local container cannot resolve github.com or raw.githubusercontent.com
and has no full checkout; integrated builds and tests have not been run.
These source changes require actual Windows/Linux compilation, SPURS race
and shutdown stress, reservation/watch checks, generated-code differential
tests, GPU debug-layer validation/pixel comparisons and fence-wrap stress.

The allocation mailbox is a narrow recycling experiment rather than a
general worker-local allocator. The scheduling preference is bounded and
does not prove cross-queue freedom from deadlock. Row publication changes
write granularity for synchronized local surfaces only. D3D12 indirect
eligibility is intentionally strict; the extra upload allocation is bounded
by FRAME_COUNT * MAX_DRAWS * 32 bytes. Shader prewarm may add redundant CPU
work and must be measured. No FPS result or speedup is claimed. Keep draft
pending integrated validation and XRD664 A/B tests, one switch at a time.

## Follow-up validation and fixes

The leaf-drain compile definition now propagates to linked lifted translation
units when the existing fast-return build option is enabled. No generation-time
option is enabled implicitly. Waiter-priority credit is restored only by a
successful oldest-ready dispatch, not a failed/blocked poll. CTest now includes
the three generator fixtures and a native waiter-priority selection fixture.

The isolated priority fixture passed with GCC and Clang (`-O2 -Wall -Wextra
-Werror -fsanitize=undefined`): 65,536 dispatches, 30,761 preferred selections,
10,346 empty/blocked polls per compiler, plus explicit fairness/barrier cases.
Exact header blob `3c1249827e80cd56fbdaf934685dbc170d945a3b`, test blob
`a4320dca43f77cf96a6603476c578f7728325f93`. This models the existing
barrier predicates; it is not concurrent SPURS runtime validation.

### Constant reuse and measurement follow-up

FIFO constant generation tracking now requires an explicit self-identity
owner token; a copied state cannot inherit the trusted writer contract.
A full rebuild is required for the changed rsx_state layout. The tested
portable helper is used directly by D3D12. Exact comparison remains the
fallback and the audit failure latch remains active for the backend lifetime.

GCC and Clang with undefined-behavior sanitization both passed 65,536
constant snapshot/slot/upload comparisons, including 32,238 tracked hits
and 503 full-bank audits each, plus injected audit failure and revision
wrap fallback. Tested helper blob `a941442481f9dd90403c3a3ed6f20d36f6ba4b2a`,
fixture `235f13d8d1f3a69497a865762312d53d626a2ffb`, dependency headers
`70bc09073f1547fb923f2f5d8c0b89c762cc2a1d` and
`bc62097057ae7645ab9df6c494f526d36a1796e3`. These are CPU-side
comparisons, not GPU resource/fence or writer coverage validation.

All four SPU region generator tests and three PPU memory generator tests
passed in isolated copies of the exact module and fixture blobs; the
register_regions dependency was copied through the _candidate function.
SPU module `4b7b1f94ad54019f6b533c303c0c9b75b828b8f6`, fixture
`8fd0e23f15e3c5e3eb16c23a6fa796e6f92305b9`. No generated native title
execution was performed.

With PERF=1, the new [PERF-R4] line reports interval counters for tracked
VP constant hits/audits, FP watch hits/failure, exact PSO input hits, indirect
runs/draws and FP prewarm work/use/waste. Prewarm logical program bytes
are separated from replay hashbytes; the prewarm duration is a subphase
of record time, not an additional independent total. Use these counters
to reject inactive experiments before comparing title frame times.
