# Persona 5: host optimization build notes

The retail target writes `Persona5.exe`. The Feb 26, 2016 prototype target
writes `xrd664.exe` and uses `XRD664` as its default window title. Its guest
PS3 title ID remains `TEST00000`.

The P5 runners enable the reviewed SPURS shared-image path and D3D12 sampler
and resident-cache indexes by default. Split vertex-constant snapshot recording
(`RSX_SPLIT_VP_SNAPSHOT=1`) also defaults on for both P5 targets: reuse avoids
copying the 8 KiB bank, and changed snapshots retain the contiguous upload.
Explicit environment values still win, including `RSX_SPLIT_VP_SNAPSHOT=0`
for the original early contiguous capture. The live-draw cache flags default to `1`, but only take effect
when the optional `RSX_LIVE_DRAW` renderer is explicitly enabled; the P5 helper
does not enable that renderer. SSE2 texture decoding is selected automatically
on x64. IPO and PGO remain opt-in, independent of `P5_SPU_AVX2` and the
generated-source directory.

`P5_SPU_AVX2` remains off by default so a portable build runs on hosts without
AVX2. Enable it only for an AVX2-capable CPU, for example:

    cmake -S p5_npeb02436 -B p5_npeb02436/build -DP5_SPU_AVX2=ON

The release-specific native SPU loop is also left off until its exact retail
source and real capture replay are validated. Record the exact compiler,
linker, source/lift hashes and configuration with benchmark results.

## P5 default configuration (all PR optimization paths)

Both P5 runners now apply the full shared 44-setting list before runtime
initialization when `P5_ENABLE_HOST_OPTIMIZATION_DEFAULTS` is ON (the
default). The following 16 additions supersede the earlier opt-in P5
configuration:

- `RSX_D3D12_SAMPLER_KEY_RECENT=1`
- `RSX_D3D12_SRV_TABLE_INDEX=1`
- `RSX_D3D12_SRV_SPARSE_RESET=1`
- `RSX_D3D12_SRV_BATCH_PINSET=1`
- `SPU_DISPATCH_CACHE_ASSOC=1`
- `SPU_MT_OVERLAY_CACHE=1`
- `RSX_FP_METADATA_DIRTY_MASK=1`
- `PS3RECOMP_VM_WRITE_WATCH=1`
- `RSX_D3D12_TEX_WATCH_SHADOW=1`
- `RSX_D3D12_TEX_WATCH_REUSE=1`
- `RSX_D3D12_TEX_LAYOUT_CACHE=1`
- `PS3RECOMP_SPURS_STORE_WAKE=1`
- `PS3RECOMP_SPU_WATCH_INDEX=1`
- `RSX_RAW_UPLOAD_PERSISTENT=1`
- `RSX_RAW_COALESCE_PREFLIGHT=1`
- `RSX_RAW_COALESCE_PAIR=1`

`PS3RECOMP_SPURS_STORE_WAKE` activates the request-line watches that the
watch index optimizes. The ordinary lifted dispatch cache and raw upload
reuse already default on; explicit disable settings remain authoritative.
Profiling (`PERF`, `PERF_GCM`), strict write-watch failures, SPU shadow
validation, optional renderer selection, and unrelated runtime experiments
are not enabled by this list. Build-time AVX2/IPO/PGO/native-loop selection
is unchanged. The standalone SDK and other runners retain their original
defaults.

**Experimental default configuration requested for the draft PR, not
validated for release.** In particular write-watch page protection and
qualified checksum skipping may affect guest-memory writers and graphical
correctness, and persistent raw reuse needs actual fence validation.
Set `PS3RECOMP_VM_WRITE_WATCH=0` to disable write watching entirely, or
`RSX_D3D12_TEX_WATCH_REUSE=0` to retain checksum shadow comparison only.
Set `RSX_RAW_UPLOAD_PERSISTENT=0` to restore submission-local raw packet
reuse, `RSX_RAW_COALESCE_PAIR=0` to restore one-header coalescing, and
`PS3RECOMP_SPURS_STORE_WAKE=0` to restore timed wake behavior. Each added
flag accepts explicit 0. Rebuild either P5 target with
`-DP5_ENABLE_HOST_OPTIMIZATION_DEFAULTS=OFF` to omit the entire shared
environment default list; separately configured build options are unaffected.
The effective values are printed in the startup `[host-opt]` line.

## Scene-complexity fast paths

Both P5 runners default the following switches on (unless explicitly overridden):

- `RSX_D3D12_STATE_CACHE=1`: skip redundant state, PSO and SRV table binds within the normal draw loop. PSO identity is guarded by the eviction epoch; all bindings are invalidated at alternate draw paths and target changes.
- `RSX_D3D12_SRV_BATCH=1`: batched SRV copies and exact reuse of recently materialized descriptor tables within the same submission. Resource references are retained while indexed; every slot and descriptor is compared. Transitions and feedback copies are unchanged.
- `RSX_D3D12_LAST_PSO=1`, `RSX_FP_METADATA_ASSOC=1`: last PSO lookup and two-way shader metadata cache.
- `RSX_FP_METADATA_PARTIAL_REFRESH=1`: after exact instruction validation, re-decode only the inline CONST vec4s whose guest bytes changed. Unchanged nonfinite constants are not counted again by the decode diagnostic.
- `RSX_FP_METADATA_LAZY_CONSTANTS=1`: PSO and texture-prepass consumers validate program bytes and obtain code identity without decoding changed CONST payloads until a recording consumer needs their values. Dirty vectors accumulate across validated captures, and code mutation rebuilds the layout. Cache storage is bounded to 128 vec4s per 4 KiB program; the cold hash/texture/layout scan is shared. `PERF-FP-METADATA` reports actual vector decodes and code-only deferred refreshes; nonfinite diagnostics may be deferred until consumption. Explicit 0 restores eager decoding.
- `RSX_D3D12_FP_CONSTANT_REUSE=1`: exact per-submission reuse of identical known buffered FP constants and alpha state for the same program/code key. Unknown layouts and literal-constant mode retain their original per-draw upload. `PERF-FP-CB` reports reuse and bytes saved.
- `RSX_RAW_INDEX_SIMD=1`, `RSX_RAW_PRIMITIVE_SIMD=1`: SSE2 index decoding and primitive expansion on supported inputs.
- `RSX_RAW_RESTART=1`: use GPU attribute fetch for eligible indexed restart draws. Snapshot raw indices, compare the marker before base-index wrapping, expand each segment separately, and keep the CPU path for unsupported layouts, insufficient capacity, and strip/fan draws with nonzero base or out-of-range indices (the legacy CPU strip/fan base-index behavior differs). `PERF-RAWFALLBACK` reports successful restart GPU draws and rejection reasons.
- `RSX_RAW_COALESCE=1`: combine contiguous, triangle-aligned index ranges within one non-incrementing FIFO packet into one raw GPU-fetch draw (at most 12,288 elements). Only the D3D12 backend opts in; the pair extension below permits two adjacent headers, never state merging; restart/conditional/ZPASS draws, incomplete predecessor, non-contiguous index mapping, known active color/depth feedback, enabled vertex textures, alternative renderer or draw-boundary diagnostics. If the raw plan fails, consume none of the candidate words and dispatch the original callbacks. `PERF-RAWCOALESCE` reports attempted groups, combined draws and avoided callbacks. Compare captures with the flag disabled before release.
- `RSX_RAW_FREQUENCY_RANGE=1`: snapshot only the referenced modulo interval when vertex IDs do not cross a frequency wrap. Permit based-index triangle/quad lists with modulo frequency only when the divisor is a power of two dividing the 20-bit wrap and the base is a multiple of that divisor; modulo-one always selects zero. Other based-frequency combinations and legacy strip/fan differences retain their CPU fallback. Explicit 0 restores the previous range and eligibility rules.
- `RSX_RAW_UPLOAD_ASSOC=1`: two-way raw packet cache; the configured P5 budget is 64 entries. Probe the most recently used way first, retain exact plan, ID, index and guest-byte validation, and report second-way hits in `PERF-RAWREUSE`.
- `RSX_RAW_SHARED_BOUNDS=1`: compute vertex ID bounds once for both native-indexed and expanded raw packet preparation. Do not populate or rebase dense IDs until the indexed plan fits. Both raw switches can be disabled individually to compare against the previous path.
- `RSX_LD_PARALLEL_TEXTURE_HASH=1`, `RSX_LD_TEXTURE_LRU=1`: optional live-draw texture hash and eviction paths. These do not select the live-draw renderer.

`GCM_FIFO_HISTORY=0` disables the default per-word diagnostic history ring for the P5 runners; set it to 1 for fault investigations. Other explicit environment settings still win. Standalone SDK and other title runners retain their previous defaults. `P5_ENABLE_HOST_OPTIMIZATION_DEFAULTS=OFF` suppresses the P5 environment defaults.

These switches are enabled per the requested performance configuration, not a claim of measured gameplay improvement. Use `PERF=1` and compare identical warmed scenes with individual flags set to 0 (FIFO history set to 1); record `PERF-DRAW-STATE`, `PERF-SRV`, `PERF-GPUFETCH`, `PERF-GCM` and visual parity. The descriptor and PSO changes never skip a draw, barrier or feedback copy. Additional raw-fetch frequency/layout coverage and cross-stage shader-memory coherency require separate correctness validation. Compare restart-enabled and disabled gameplay captures before merging.

## Additional P5 default-enabled scene-complexity paths

Set `RSX_D3D12_SURFACE_MEMBERSHIP=1` to avoid repeated color/depth
pool scans for ordinary textures. Build an exact resident-address set
before depth pinning and rebuild after all attachment allocations, before
SRV preparation. Positive lookups retain the original slot and latest-write
selection, including layout-aware depth aliases. The snapshot is local to
the prepass and is never reused across allocations or submissions. Overflow
fails open. `PERF-SURFACE` reports negative scans avoided / eligible queries
(color and depth separately); compare warmed scenes with the switch set to
0 and 1. P5 defaults to 1; other runners remain opt-in. Windows integration
and gameplay A/B measurements are still required.

Set `RSX_D3D12_TEXTURE_PICKER=1` (requires
`RSX_D3D12_INDEX_CACHE=1`) to use the sorted resident index as the authority
for sparse-mode misses. Prefer the same first stale matching unused slot;
otherwise lazily build a heap ordered by empty slot first, then original
LRU age and slot index. Successful uploads/hits consume slots without
changing the frozen heap keys. Any failed upload after slot selection
disables this path until the next submission rebuilds the resident index.
Exact snapshot and bypass modes retain the original full-scan miss
selection. No checksum, upload, retirement or texture identity is skipped.
`PERF-TEXPICKER` reports full miss scans avoided, heap builds, and index
rebuilds. P5 defaults to 1; compare 0/1 in a warmed texture-heavy scene.

Set `RSX_D3D12_SAMPLER_TABLE_INDEX=1` to index the existing per-submission
sampler descriptor tables with a 256-bucket open-addressed index. Descriptor
bytes and the full hash still determine identity; slot ordering, the 128
table limit, shader-visible heap capacity, and the existing last-key
fast paths are unchanged. The index resets alongside the table count and
falls back to the original scan if disabled or inconsistent.
`PERF-SAMPLERINDEX` counts indexed lookups, probes and hits. P5 defaults to 1;
D3D12 builds and warmed-scene A/B measurements remain pending.

Set `RSX_RAW_UPLOAD_CACHE_SLOTS=32` or `64` to test larger raw packet
working sets in D3D12. Both P5 runners default to 64. Explicit 16, invalid
values, and unset outside the P5 defaults retain the original 16-slot mapping. Both direct and associative modes support these sizes; exact
packet/guest-byte comparisons, submission-local reuse and immutable published
upload offsets remain unchanged unless the persistent extension below is active. Allocated CPU snapshots are bounded by
8/16/32 MiB respectively (lazy allocation, 512 KiB per slot; excluding
fixed metadata). `PERF-RAW-CAPACITY` reports configured slots and retained
snapshot bytes. Compare `PERF-RAWREUSE`, vertex time, memory and frame
times before selecting a larger value; this is a capacity experiment,
not automatic tuning; the persistent extension below is separate.

Set `RSX_VP_BULK_UPLOAD=1` to batch big-endian vertex program and constant
words in the existing contiguous incrementing FIFO run handler. SSE2
converts four words per operation where supported; a scalar helper is
available on other little-endian hosts. Keep cursor/high-water behavior,
microcode dirty detection, exact float bit patterns, constant LOAD/lane
ordering, and the dirty slot interval. The existing scalar path handles
unsupported or wrapping ranges, and runs when TCONST_DBG or SEQ_DBG
diagnostics are present; RSX_TRACE and the original LOAD handler remain
unchanged. No changes to optional live-draw/draw-engine dispatch or
non-incrementing packets. P5 defaults to 1; compare `PERF-GCM` walker time and
gameplay parity with the flag off/on.

All five settings above are applied by the shared P5 startup default list
when `P5_ENABLE_HOST_OPTIMIZATION_DEFAULTS` is enabled. Explicit overrides
win; use 0 for each Boolean switch and 16 for the original raw-cache size.
Other title and standalone SDK defaults are unchanged. The 64-entry choice
is a requested performance configuration, not a measured optimal size.

## Sampler translation reuse

`RSX_D3D12_SAMPLER_KEY_RECENT=1` extends the existing
`RSX_D3D12_SAMPLER_KEY_CACHE=1` from one exact translated key to eight recent
keys, probing the last hit first. On a miss retain the normal translation
and sampler table lookup; cache only successful owners in the current
submission. Full key equality includes all original shadow and sampler
register inputs, and the cache is cleared with the table count. The visible
128-table sampler budget is unchanged. `PERF-SAMPLERKEY` counts queries and
translations avoided with both cache capacities. P5 defaults to 1; other runners retain the original one-entry behavior unless enabled.

## SRV reuse and reset experiments

- `RSX_D3D12_SRV_TABLE_INDEX=1` (with `RSX_D3D12_SRV_BATCH=1`) replaces the
  four-entry recent table cache with 32 entries across 16 two-way sets.
  The last-hit check still precedes hashing. The fingerprint is only a
  selector; complete resource identities and descriptor bytes determine
  equality. Per-set LRU eviction and reset drop only retained CPU identity
  references. Existing immutable shader-visible table owners, barriers,
  feedback copies and normal GPU retirement are unchanged.
- `RSX_D3D12_SRV_SPARSE_RESET=1` tracks the first fill of each descriptor
  cache slot, including null descriptors. Reset releases exactly those
  entries rather than scanning all 2,048 slots. Replacing a valid slot
  neither duplicates the list nor changes resource reference ownership.

The two switches are independent and now default on for P5; other runners remain opt-in. Compare `PERF-SRV`,
`PERF-DRAW-STATE` and `PERF-SRV-RESET` in warmed material-heavy scenes.
`PERF-SRV-RESET` reports visited descriptor-cache slots and table-cache
capacity. The larger table cache can retain up to 640 references during
the descriptor prepass; these are released at the existing prepass reset.

## Texture write-watch shadow measurement (not checksum skipping)

Set `PS3RECOMP_VM_WRITE_WATCH=1`, `RSX_D3D12_TEX_WATCH_SHADOW=1`,
`PERF=1` to measure a potential clean-epoch fast path for sparse-mode
single-face textures from 4 KiB to 1 MiB. Only currently committed
PAGE_READWRITE ranges are armed; existing read-only, executable, or guard
ranges are skipped conservatively. The watch is armed before decode and
published only if clean after the upload and checksum. With `RSX_D3D12_TEX_WATCH_REUSE=0`, reuse still executes
the original sparse checksum, and a clean claim is compared with the
result; dirty, raced, or disagreeing stamps are discarded and never
rearmed on a mere checksum hit. Exact-snapshot and bypass modes are
unchanged. The separately controlled qualified reuse mode below now defaults on for P5.

`PERF-TEXWATCH` reports eligible/armed/published uploads, clean/total
checksum queries, dirty/raced/mismatch counts and aggregate probe/checksum
time (probe excludes the final shadow recheck). The denominator includes
untracked eligible checksum queries. A clean candidate must remain clean
through its checksum before counting as agreement. For a useful experiment
measure stable scenes and streaming/animated textures, watch fault/OS-write
behavior, visual parity and native Windows integration. The existing
write-watch page-protection machinery can interfere with unannounced OS
writers. Both watch switches now default on for P5 as requested, but
native validation is still required; disable them for baseline runs. Use
`PS3RECOMP_VM_WRITE_WATCH_STRICT=1` only for diagnostic runs (fatal on
reported missed OS-write hooks).

## SRV batch pinned-slot bitmap

`RSX_D3D12_SRV_BATCH_PINSET=1` (with the SRV batch path enabled) uses a
256-byte batch-local bitmap in place of the previous scan of earlier source
buckets. Exact matching descriptors need no conflict search; a mismatching
pinned CPU-only slot still spills to its dedicated request slot, and
replacing an unpinned slot uses the same COM reference ownership. Single
writes, oversized batches, and the unavailable-heap fallback keep their
original paths. Compare `PERF-SRV` counts and preparation time with 0/1:
descriptor output and create/copy counts should agree. P5 defaults on; other runners remain opt-in.

## SPU lifted dispatch associativity

`SPU_DISPATCH_CACHE_ASSOC=1` changes the existing 512-entry per-thread
lifted-dispatch cache to 256 two-way sets. Fold upper PC bits into the set
index and probe the most recent way first; prefer empty or stale-generation
entries before per-set LRU eviction. Context identity, registry generation,
resident-code generation, image/overlay/task IDs, relocation, negative
admission and shadow validation keep their original policies. A declined
negative store does not change the replacement state. The cache retains its
512-entry budget and adds 256 bytes of per-thread replacement metadata.

This is separate from the SPU registry victim cache and does not modify the
musttail dispatcher or bypass its registry diagnostics. P5 defaults on; use
`SPU_DISPATCH_CACHE=shadow` with assoc 0/1 to compare the existing
`[spu-dcache]` hit/miss/mismatch counters. Do not benchmark FPS in shadow
mode, which deliberately re-resolves hits. Compare normal-mode gameplay
with the same title, build and scene after shadow validation.

## Musttail overlay-first registry cache

`SPU_MT_OVERLAY_CACHE=1` memoizes the existing ordinary musttail dispatcher's
overlay-first/base-image registry result in 256 per-thread entries keyed
by PC, overlay, base image and append-only registry generation. Even
negative entries expire on registration. Cross-image diagnostics are
never memoized, including a wildcard NULL registration followed by a
base lookup; both diagnostic calls retain their original order. This
does not change the separate full residency-aware resolver, special
branch intercepts, or the Clang musttail call. Base-only branches use
the original lookup. The new runtime and game dispatcher must be built
together. P5 defaults on; evaluate actual overlay-active dispatch frequency
and normal-mode frame times against explicit 0 before release.

## Fragment constant dirty mask

`RSX_FP_METADATA_DIRTY_MASK=1` adds a 16-byte index to the original dirty
bytes. For a bank of at least 16 inline constants with at most 16 dirty
vectors and at least half the slots clean, visit only the set bits in
ascending order. Small or dense banks retain the original scan; code-only
deferred refreshes, constant decode order, exact program-byte validation,
nonfinite sanitization and code-layout rebuilds are unchanged.
`PERF-FP-DIRTY` reports sparse decodes and clean constant slots skipped.
P5 defaults on. The synthetic mark/visit benchmark does not include the
program validation or actual floating-point decode; use real frame-time
measurements before release.

## Further texture and SPU watch experiments

- `RSX_D3D12_TEX_WATCH_REUSE=1` additionally requires both original
  write-watch/shadow flags. Eight clean checksum agreements qualify each
  resident stamp. Skip at most 15 successive checks, then audit with the
  original checksum. Any clean-epoch mismatch trips a backend-wide circuit
  breaker until reinitialization. Dirty/untracked/refused ranges and
  exact/bypass modes keep the original decision. Never use a synthetic
  checksum to validate another slot. `PERF-TEXWATCH-REUSE` reports skips
  and breaker state. **Experimental**: no native hook or gameplay validation
  has been completed; audits are not a proof of coherence or an exact-byte
  comparison. Do not use this as a correctness guarantee.
- `RSX_D3D12_TEX_LAYOUT_CACHE=1` caches 64 exact format/dimension/pitch/mip
  layouts, without caching guest data or bypassing span validation.
  `PERF-TEXLAYOUT` reports hits/misses. Cache entries contain only immutable
  geometry metadata. The decoded DXGI format is derived from the existing
  base-level classification rather than recomputed.
- `PS3RECOMP_SPU_WATCH_INDEX=1` distributes caller-owned reservation watches
  among 256 buckets using their aligned line address. Add/remove/notify
  remain under the same lock; matching callbacks retain reverse registration
  order. This affects the store-wake path only when watches exist. It
  does not change guest reservations or notification conditions.

All these switches now default on for P5, including the experimental checksum-skipping path and its watch prerequisites. Other runners remain opt-in.

## Persistent raw upload packet reuse

`RSX_RAW_UPLOAD_PERSISTENT=1` (with existing raw upload reuse enabled)
keeps a separate CPU identity cache for each of the two VP upload halves.
Only after the existing submission-fence wait can current entries from that
same half become prior entries. A prior entry is reusable only with exact
plan, vertex IDs, indices and guest range bytes AND the identical current
monotonic allocation cursor. Advance the cursor by the complete packet
size on a prior hit, without copying the packet again; no gaps or new GPU
allocations. Current-submission hits retain the original no-allocation
behavior. Unused prior entries expire on the next rollover, ambiguous
cursor resets invalidate entries, and VP_TESTTRI disables the experiment
because its debug writes bypass the cursor.

`PERF-RAW-PERSISTENT` reports prior hits. The configured snapshot limit is
per half (at 64 entries, up to 64 MiB total instead of 32 MiB); normal
nonpersistent mode still allocates only one cache. This is deliberately
limited to stable draw ordering and exact offsets, not a general persistent
GPU geometry allocator. P5 defaults on; native fence/graphics integration and
warm-scene measurements remain required.

## Cheaper rejection and adjacent-packet coalescing

- `RSX_RAW_COALESCE_PREFLIGHT=1` rejects speculative complete triangle
  runs before feedback/address scans or shader/slot preparation when
  the existing raw path is disabled, the required pipeline or attribute
  is unavailable, or the output cannot fit the current vertex capacity.
  The ordinary callbacks retain their original fallback. The new
  `PERF-RAWCOALESCE-REJECT` counters distinguish state, preflight,
  feedback, preceding partial primitive, address and raw-plan rejection.
- `RSX_RAW_COALESCE_PAIR=1` extends the existing coalescer to two complete
  adjacent published nonincrementing DRAW_INDEX_ARRAY headers on subchannel
  zero, within one mapped IO page and the original 48-word/12,288-element
  cap. Both packets must end on triangle boundaries; the full index range
  must be contiguous. No partial pair is accepted. Require no FIFO history,
  per-word or branch diagnostics, active CALL or post-flip limit, and spend
  the second header's tick budget. The original RSX and backend checks
  (including restart, conditional rendering, ZPASS, feedback, mapping,
  unfinished predecessor and raw-only admission) still apply. A rejected
  pair leaves both headers for the original per-packet processing.
  `PERF-GCM-PAIR` counts candidates, complete attempts and accepted pairs.

Both switches now default on for P5, and the existing coalescer must be enabled.
The pair path deliberately does not cross jumps, wraps, state writes,
other subchannels, diagnostics or arbitrary numbers of headers. Native
FIFO traces, framebuffer parity and gameplay benchmarks remain required.

## SPU registry cache

Both P5 builds default to `PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE=ON`. On a primary
registry cache collision, a second per-thread table retains evicted positive
and negative entries using a different index. The primary hit path, exact
image/address keys, registration epoch and wildcard precedence are unchanged.
The default 256-entry table adds approximately 6 KiB per host thread on x64.
Configure with `-DPS3RECOMP_SPU_LOOKUP_VICTIM_CACHE=OFF` to compare against
the original cache. Standalone SDK builds keep their existing default (OFF).
The optional full-key hash mixer remains independent and off by default.

A synthetic registry model on Linux (GCC 14.2, -O3, 32 overlapping images,
2,097,152 timed lookups per pattern, median of three alternating runs) using
the production victim helper reduced registry walks from 100% to 0% on
aligned 1/2 KiB collision traces. A mixed-image trace improved from 21.07 to
3.36 ns/lookup; a wide random trace improved from 157.48 to 151.67 ns/lookup.
Dense, cache-friendly and negative-only traces sometimes cost an extra
0.25-1.04 ns/lookup; the cache is a workload tradeoff, not a universal
speedup. This is not a P5 frame-time benchmark. Run the included
`spu_lookup_victim_cache_0/1` CTests and compare real gameplay before merge.
To reproduce the model benchmark on Linux from the SDK root:

    for mode in 0 1; do
        cc -std=c17 -O3 -Iruntime/spu -DPS3RECOMP_SPU_LOOKUP_VICTIM_CACHE=$mode \
            tests/bench/spu/bench_lookup_victim.c -o /tmp/bench-lookup-$mode
    done
    /tmp/bench-lookup-0
    /tmp/bench-lookup-1

The output columns are workload, ns/lookup, registry-walk fraction and
result checksum. Compare checksums as well as timings; alternate run order.

## IPO

Configure the usual P5 build with -DP5_ENABLE_IPO=ON. CMake checks support
for C and C++ before enabling Release IPO on the game and runtime targets.
Large generated units can increase link time and memory substantially.

## PGO

Use a dedicated Release build directory and keep generated sources and all
other flags unchanged between the GENERATE and USE configurations.
Training is not a performance benchmark. Cover representative gameplay,
menus, battles and streaming, and terminate normally to flush profiles.

### clang-cl (recommended Windows toolchain)

Use the existing clang-cl build and its MSVC-compatible linker. Add
-DP5_PGO_MODE=GENERATE at configure time, build Release, and collect raw
profiles (PowerShell):

    $env:LLVM_PROFILE_FILE = "C:/profiles/P5-%p.profraw"

Run the instrumented executable on representative gameplay. Use a normal
exit so the profile runtime can flush its counters. Merge profiles with
llvm-profdata from the same LLVM installation. Pass only raw profile files;
passing the directory also makes llvm-profdata inspect unrelated files:

    $profiles = Get-ChildItem C:/profiles -Filter 'P5-*.profraw' | ForEach-Object FullName
    if (-not $profiles) { throw "No P5 raw profiles found" }
    llvm-profdata merge -output=C:/profiles/P5.profdata $profiles

Reconfigure the same build with -DP5_PGO_MODE=USE and
-DP5_PGO_DATA=C:/profiles/P5.profdata, then rebuild. Use a directory containing
only the raw profiles from this training build. Do not mix training runs
from different revisions or LLVM versions.

CMake queries the compiler resource directory and adds its lib/windows
directory to the link search path for the training executable. Clang adds
the appropriate compiler-rt profile default-library directive to its COFF
objects; do not pass GNU driver-only flags directly to link.exe or lld-link.
If the matching profile runtime is installed elsewhere, explicitly set
-DP5_CLANG_PROFILE_LIB_DIR=C:/path/to/lib/windows. The runtime library must
match the compiler version and target architecture.
Configuration requires matching C and C++ Clang versions and performs a
small compile/link probe using both languages and the selected profile library
directory. It never runs the probe. A successful link checks architecture and
link compatibility, not the exact provenance of an overridden compiler-rt
library; the override still must come from the matching LLVM installation.

Reference: https://clang.llvm.org/docs/UsersManual.html#finding-clang-runtime-libraries

### GNU-driver Clang

Add -DP5_PGO_MODE=GENERATE to the configure command, build Release, then set
LLVM_PROFILE_FILE to an absolute path such as P5-%p.profraw before running.
Merge the collected profiles with matching llvm-profdata, for example:

    llvm-profdata merge -output=P5.profdata P5-*.profraw

Reconfigure the same build with -DP5_PGO_MODE=USE
-DP5_PGO_DATA=/absolute/path/P5.profdata, then rebuild.

### Native MSVC and GCC

Native cl.exe is not currently supported by the runtime/lifted code.
GCC PGO is not configured. IPO may be available independently through
CMake's capability check.

## Verify

Inspect actual compiler and linker commands; use matching profile-tool
versions and investigate stale/missing-profile warnings. Compare clean
unprofiled Release and profile-use builds with identical assets, scene,
runtime switches and frame pacing. Do not change guest FP semantics.
