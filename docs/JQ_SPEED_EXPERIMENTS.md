# JQ speed experiments

These launch-time switches default off. Test independently; neither changes
the worker count or turns a guest wait into a host-side completion.

- SPURS_JQ_DISPATCH_HEADS=1: maintain a FIFO per queue, choose the runnable
  head with the smallest original global sequence. A blocked head prevents
  all its later jobs from being runnable under the existing barrier predicates.
  Scans at most 16 heads rather than every queued task. The original scan
  remains the default. Pending/tag/barrier lists, locks, wakeups, SPU0 lease,
  synchronous fallback and completion semantics are unchanged. This can be
  slower when the original global head is already runnable; measure.
- SPURS_JQ_SHARED_FINGERPRINT=1: requires SPURS_JQ_SHARE_IMAGES=1. Associate
  the existing full-image fingerprint with the immutable snapshot, initialize
  before publication and compute lazily inside the first dispatch. The
  snapshot's existing refcount protects the cache. Concurrent first uses may
  hash twice, but neither blocks. Guest-byte comparisons at image capture are
  unchanged. No EA-only reuse or cached resolved function pointer. The existing
  registry and masked/raw fallback are unchanged. For images that never overlap
  in lifetime the existing TLS cache may be cheaper; compare lookup phase.

Offline report (does not require a game run or flip events):

    python tools/jq_trace_report.py trace.txt > jq-report.json

Uses JQ_ADMIT, JQ_EXEC, JQ_COMPLETE and optional SERIAL, FLAGS, IMAGE, SYNC
and TARGET events. Reports observed queue-delay, execution-wall and publication
latency percentiles by queue, per-job records and observed sync wall time.
Duplicate/reused keys and incomplete jobs are excluded. On POSIX the current
trace emits host tid 0, so image/target correlation is withheld. Queue lifetimes,
serial epochs, barrier eligibility and complete dependency edges are not
recorded; neither zero dropped events nor matching records prove the population
complete. The tool does not attribute exclusive critical-path time or add
overlapping waits as if serial. Extend only after seeing real captures.

Local isolated verification (Linux):
    python tools/test_jq_trace_report.py
    cc -std=c11 -O2 -Wall -Wextra -Werror -pthread tests/test_jq_speed_helpers.c -o jq-speed-test
    ./jq-speed-test

The two Python tests and combined C harness passed. The latter compares the
per-queue helper with a scan oracle over 4096 generated jobs with barriers and
out-of-order completion; checks concurrent first-use and image lifetime
replacement. These are synthetic helper tests, not a full runtime integration
build, Windows test run or performance measurement. The four Windows JQ
fixtures were updated to provide the new dispatch stub. Run them with each
flag disabled and enabled on the target checkout. In a representative XRD664
scene compare matched one-worker and two-worker captures, job-phase timings,
audio holes, underruns and p50/p95/p99 frame times. Keep guest descriptor
allocation, reset elision, interpreter changes, SIMD and reservation indexing
separate until measurements justify them. No default P5 settings changed.

## Second batch: host allocation, local-store staging, raw RSX indices

- Existing SPURS_JQ_ALLOC_RECYCLE=1 now also pools up to two header-only
  allocations when image sharing is enabled. These never enter the inline
  binary size classes, and normal shutdown drains every class. Guest-owned
  CopyPush descriptor allocation/free remains unchanged; retaining guest EAs
  would change lifetime/allocator behavior and needs actual allocation profiles.
- SPU_JOB_RESET_RANGES=1 admits only immutable JQ descriptor/binary snapshots
  with completely contained DMA/cache lists, bounded non-overlapping LS
  layout and at least 16 KiB of additional overwritten bytes. Clear gaps,
  alignment padding and all non-LS state; the existing staging copies retain
  their original order. Reject invalid/overflowing/small layouts to the
  existing prefix reset. No assumption that arbitrary scratch is unused.
- RSX_RAW_INDEX_SIMD=1 uses baseline SSE2 for 16/32-bit big-endian index decode
  on non-flat contiguous indexed triangles, plus unsigned bounds and rebasing
  for raw indexed packets. Primitive expansion, immediate indices, wrapping
  source indices, flat shading, raw-upload validation and other architectures
  retain scalar behavior. No new CPU ISA requirement on x86-64.

Local Linux helper check (actually executed, not a complete runtime build):

    gcc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test_speed_staging_indices.c -o speed-staging-test
    ./speed-staging-test

PASS: 1026 index width/count combinations (unaligned source, arbitrary base,
tails, unsigned extrema and output canaries) and 200 full 256 KiB staging
comparisons against scalar reset/copies plus rejected-layout cases. The
Windows shared-header lifecycle regression was extended but not executed.
No real game, D3D12 or Windows integration measurement available.

## Third batch: SPU resolver misses and membership index

- SPU_DISPATCH_CACHE_MISSES=1 adds generation-qualified complete NULL
  resolutions to the existing dispatch cache; SPU_DISPATCH_CACHE=0 still
  disables it. No negative entries for bounded resident overlays (the
  verification can depend on live LS bytes). Full lifetime, image, task,
  overlay, residency, registry-generation and PC key preserved. Shadow mode
  re-resolves NULL hits too and clears the entry identity on disagreement.
- PS3RECOMP_SPU_HOLDER_INDEX=1 adds a pointer-validated slot hint under
  the existing lock-line lock, speeding membership and removal after the
  first registration. Stale hints fall back to a scan; swap-removal repairs
  the moved entry. No change to writer notification scans, watches, live-line
  counters, lock-free retargeting, atomic fences or LR event publication.
  The per-line holder index remains deferred.

Local Linux policy tests (minimal context fixture, not a runtime build):

    gcc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test_spu_speed_indexes.c -o speed-indexes-test
    ./speed-indexes-test

PASS: key invalidation, overlay rejection, original positive-hit semantics,
40,000 randomized holder operations including stale slots. Original JQ helper
and trace tests also reran successfully. The real interpreter handoff fixture
now includes a registration-after-miss regression in off/on/shadow modes;
it was not run locally. Run the existing real coherency fixture with the
holder flag on and off, including range cleanup and ABA/wake tests.
All experiments retain default-off switches (header pooling extends the
existing opt-in). No measured title speedup or full build is claimed.

## Fourth batch: decode, DMA, primitive expansion and idle images

Four of the eight follow-up opportunities, independently opt-in:

- SPU_INTERP_DECODE_CACHE=1: 512 direct-mapped decoded instructions per host
  thread, keyed by exact PC and the freshly fetched 32-bit live instruction.
  Same-PC replacements, DMA'd overlays, PC-relative decoding and context
  reuse never bypass the live fetch. No lifted-pointer or executed-state
  caching, no changes to interpreter stop/rejoin or pause checks.
- SPU_JOB_COALESCE_DMA=1: only immutable JQ descriptor/binary snapshots with
  complete bounded lists. Coalesce byte-contiguous source and LS destination
  ranges without copying alignment gaps. Preserve cache-then-input order,
  cache pointers and aligned used size; decline malformed/non-beneficial
  plans to the existing loops. This assumes synchronized source payloads,
  as ordinary job staging does; does not coalesce asynchronous MFC commands.
- RSX_RAW_PRIMITIVE_SIMD=1: SSE2 four-triangle repeating patterns for raw
  triangles/quads/strips/fans, including flat provoking-vertex rotation.
  Non-immediate indexed expanded/flat primitives decode each referenced
  source index once in existing dense scratch then gather. Restart-enabled,
  wrapping indexed, small, immediate and unsupported paths keep old logic.
  No change to the vertex upload packet or cache validation.
- SPURS_JQ_PERSIST_IMAGES=1 with SPURS_JQ_SHARE_IMAGES=1: retain idle immutable
  snapshots in the existing 64-slot directory, each capped at 64 KiB (4 MiB
  idle payload total plus headers). Pin before full guest-byte comparison on
  every admission; collision evicts only idle snapshots, live owners remain.
  Global shutdown detaches all retained entries. Combined with the shared
  fingerprint switch this can avoid recomputing the hash across jobs whose
  lifetimes do not overlap. No EA-only identity or guest allocator changes.

Actual local Linux check:
    cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test_speed_followup.c -o speed-followup
    ./speed-followup

Four helper regressions passed, including 1600 scalar/SSE2 source-expansion
cases with tails/wrap/canaries, 200 full LS staging comparisons, decode-key
replacement/collision, and idle-directory ownership. Decoder fixture uses a
pure stand-in decoder; the real decoder differential test now checks the
actual decoder across 262144 requests, but was not executed locally. Windows
CopyPush adds --persist; it was not executed. Indexed gather integration,
actual game performance, real SPU and D3D12 runtime remain unverified.
The other four follow-up paths (guest descriptor recycling, per-line holders,
worker-wakeup tuning and further reset elision) are unchanged by this batch.

## Fifth batch: remaining four follow-up paths

- SPURS_JQ_DESCRIPTOR_RECYCLE=1 specializes CopyPush allocation and release.
  The complete immutable descriptor initializes the exact aligned allocation
  directly, skipping the redundant freed-range scan/zero-fill. A checked
  slot hint avoids the release scan. Existing first-fit placement, VM commit,
  guest accounting, failure fallback and retirement/free lifetime remain.
  This deliberately does NOT retain allocated guest EAs in an idle arena:
  that would change sys_memory_contains, available memory and reuse behavior.
- PS3RECOMP_SPU_LINE_INDEX=1 selects notification candidates from 1024
  line-hash buckets. Registry slot links survive realloc and swap-removal.
  Exact line/validity and self-exclusion checks, watches, PPU break, fences,
  and LR wake remain. Same-line registered polling stays lock-free; changed
  lines take the lock before rebinding. This may trade more retarget locking
  for shorter notification walks, so measure it independently.
- SPURS_JQ_SELECTIVE_WAKE=1 suppresses worker broadcasts on a newly admitted
  blocked job and on completion when no dispatch tasks remain. Completion
  and producer notifications are unchanged; completion with waiting work
  and shutdown still broadcast. Do not use arbitrary wake-one because a
  synchronous fallback can hold worker zero's logical SPU lease.
- SPU_JOB_RESET_TAIL=1 skips the exact 48 context bytes and 128/256 descriptor
  bytes that the immutable staging path unconditionally writes. All padding
  and optional manager-interface bytes still clear; no speculative scratch
  or dirty-page elision. Works independently of larger reset ranges.
  The additional saving is small (176/304 bytes), not a claimed speedup.

Local isolated Linux test:
    clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test_speed_final.c -o speed-final
    ./speed-final
PASS: 40,000 bucket mutations against registry membership, 10,000 release
hint comparisons, 200 full local-store tail comparisons. Real allocator,
Windows CopyPush (--descriptor), lock-line retarget/ABA/wake tests and
worker scheduling are NOT executed locally. Rebuild runtime/generated code
together (spu_context changed). Run with switches off and individually on.
No guest arena or arbitrary dirty-LS reuse is claimed.

## Review follow-up

The five implementation commits were reviewed against the original master.
Two avoidable default-path costs were corrected: resolve decode-cache policy
once per interpreter invocation, and split the baseline reservation scan from
the indexed walk rather than selecting a mode for every holder. No measured
benefit is inferred from these source changes.

Linux CI now includes the isolated helpers, actual allocator accounting,
interpreter handoff with both decode modes, flagged coherence and peer-race
runs, and complete LS snapshot staging checks with reused dirty contexts.
Windows CI builds/runs the existing JQ CopyPush, ordering, sync and SPU0
lease fixtures, including new switches. A real build/CI result is required;
adding a test to CI does not constitute a passing run.

Local exact-file suite: two Python trace tests and five C executables passed
using clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined
-pthread. Direct Git transport/Windows execution unavailable. These are
isolated helper tests, not complete runtime or D3D12/game integration.

Keep draft. The per-line index trades cross-line GETLLAR locking for shorter
writer scans. The descriptor specialization does not remove first-fit scans
or VM commit; an idle guest arena remains deliberately excluded. The reset
tail avoids only 176/304 bytes, potentially less than its extra clear-range
overhead. Benchmark all switches independently and reject any non-improving
or divergent path. Full title performance and Windows release compatibility
are outstanding; regenerate/rebuild all users of spu_context.

## Sixth batch: PPU/HLE bulk memory, audio and render/lookup experiments

- PPU/HLE block reservation checks and locked notification walks now reuse the
  existing byte-wise scanner used by SPU DMA, including modulo-32-bit range
  splitting. No extra reservation bitmap or weakened lock protocol.
- RSX_LD_PARALLEL_TEXTURE_HASH=1: alternate full-span runtime mutation hash
  (four independent word chains) for live draw fragment and vertex textures.
  All bytes remain covered. Hash values differ; do not use for persistent
  shader or content IDs. This does not change the other backend's sparse hash.
- AUDIO_SURROUND_SIMD=1: stable gain 7.1 to stereo downmix in SSE2 pairs.
  AUDIO_ADD_DATA_SIMD=1: SIMD source/prior loads and arithmetic for disjoint
  aligned PCM blocks with no existing destination reservation or active watch;
  each write still goes through vm_write_f32. Ramps, overlapping or wrapping
  buffers, reservation/watch mode, and other AddData layouts keep scalar code.
  Both require the existing AUDIO_ENABLE_SSE2_MIX=1 build and appropriate
  FP mode (no reassociation or FMA). Guest buffers must be synchronized.
- RSX_LD_TEXTURE_LRU=1: O(1) live-draw LRU victim and touch using per-slot
  links; failed full-cache replacement does not change recency, white
  entries and resource retirement retain old semantics. This does not alter
  the main D3D12 batch-used slot eviction policy.
- RSX_FP_METADATA_ASSOC=1: two-way 64-entry FP metadata cache. Full captured
  instruction/constant validation and sanitizer behavior are unchanged.
- Build defines PS3RECOMP_PPU_ASSOC_CACHE=1 and
  PS3RECOMP_PPU_PROF_ASSOC_CACHE=1: two-way per-thread caches at the original
  entry counts, indirect targets retain the registry generation check.
  Profiler assumes the same boot-time immutable inverse table as before.
  These are compile-time switches to preserve original hot loops by default.

The new helper test is tests/test_host_speed_helpers.cpp; Linux CI runs it.
No full build, Windows audio/RSX execution or title benchmark is established
by these changes. Verify both build configurations and measure each flag
independently. Associativity can trade extra comparisons for fewer misses;
the SIMD AddData path retains scalar stores and may offer limited benefit.

The bulk-memory helpers are isolated in ppu_bulk_reservation.h for direct
regression testing (including last-line wrap and exact notification order).
The parallel texture detector rotates each word-chain state and avalanches
the result; it is still a noncryptographic mutation detector, not a proof
of byte identity. CI also runs the actual FP decoder against colliding
metadata sources, constant-only mutations and instruction replacement in
both cache modes. Those actual decoder integration tests have not been run
locally. The PPU profiler's existing inverse-table publication and
registration-lifetime assumptions have not been changed.

## Seventh batch: wider texture decoding, mixed DMA PUT and event cursors

- RSX_TEXTURE_WIDE_SIMD=1: additional SSE2 paths in the shared texture
  decoder: endian-only 16/32-bit component rows, exact DEPTH24_D8 conversion,
  and 4x2 Morton tiles for all five packed-16 color formats. Preserve
  pitches, tails, padding, alpha and component bits. The depth vector path
  is disabled under fast-math; the existing scalar force switch disables
  all SSE2 paths. Default off for the new paths.
- SPU_DMA_COALESCE_PUT_RUNS=1: in the existing mixed-reservation PUT path,
  copy contiguous unmarked runs rather than one 128-byte memcpy per line.
  Defer observed marked lines; under the original lock, freshly scan marked
  lines in order and copy only deferred ones. A late mark is notified
  without replaying bytes. No change to GET, PUTLLC, PUTLLUC, single-line,
  unreserved-span or wrapping fallback. This is experimental: longer
  unlocked copies can change reservation timing; run real peer stress.
- Event ring: replace four modulo cursor updates with increment/wrap.
  Creation bounds capacity to 1..127, and the queue lock still serializes
  all cursor updates. No change to capacity, ordering or wake policy.

Actual isolated Linux checks:
    clang -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off -fsanitize=address,undefined tests/test_extra_speed_paths.c -o extra
    ./extra
    # Same command and run using gcc.
Both passed: 327680 packed texels, 1024 endian row cases, 512 depth row cases,
4000 mixed DMA spans with synthetic late marks/peer writes (including the
last 32-bit address range), all 8128 event cursor/capacity pairs. Real
concurrent DMA and event queue tests and full texture integration are
scheduled in CI, not claimed executed locally. No title speedup is claimed.
