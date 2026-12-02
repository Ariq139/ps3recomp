# XRD664 aggressive optimization series

Base: merged PR #54. This series deliberately does not weaken SYNC_JOB barriers or
guest ordering. Earlier battle capture: almost all queue-0 admission delay was
before predecessor completion; native PC counts were not CPU-time percentages.
User-reported exact SSE FMA improvement: ~3.5%; AVX2: ~21.1% versus optimized
SSE. The source diff for that local experiment was not supplied; this PR
independently ports the existing AVX2 boundary proof to SSE and does not
claim the user's benchmark result for this implementation.

## Implemented paths and switches

| Area | Switch | Default / important constraint |
| --- | --- | --- |
| SSE conditional FMA exactness | none | Replaces always-on TwoSum; exact fallback retained. Test all rounding modes. |
| Direct SSE result bits | CMake PS3RECOMP_OPTIMIZE=ON (legacy P5_SPU_TRUNC_BITS override) | Off by default; no change to AVX2 helper. |
| Allocator bitmap | PS3RECOMP_SYS_MEMORY_INDEX=1 | Off; retains exact slot order and first-fit search. |
| Descriptor allocation phase profile | PS3RECOMP_SYS_MEMORY_PROFILE=1 | Off; cumulative wall ns every 4096 calls, concurrent totals not atomic snapshots. |
| Descriptor arena | SPURS_JQ_DESCRIPTOR_RECYCLE=1 and PS3RECOMP_DESCRIPTOR_ARENA=1 | Off; one charged 64 KiB aligned reservation, 256 slots, generation tokens, fallback on full or failed reserve. |
| Runtime SIMD | CMake P5_SPU_SIMD=AUTO | Opt-in x86-64 Clang/GCC dual lift; set runtime P5_SPU_SIMD=SSE or AUTO/AVX2 before launch. CPUID + XGETBV gate. LEGACY accepts the older AVX2 override; see the grouped build profile in BUILDING.md. |
| Generalized lift promotion | spu_lifter.py --promote-float-regions --gpr-region-length 16 | Off; exact helpers in original order, no promotion across labels, calls, memory, channels or trace. Regenerate title lifts. |
| Native loop selection | CMake P5_SPU_VERIFIED_LOOP_MANIFEST=<JSON> | Off; each entry pins source SHA and exact PCs; NATIVE requires real reference/native replay. |
| Raw GPU vertex fetch | RSX_RAW_FULL_LAYOUT=1 | Off; only analyzed matching full 16-slot shader layout. Retain primitive, address, capacity, feedback, fallback and lifetime gates. |
| Pure intra-job parallel executor | runtime/spu/spu_native_parallel.h | No game call sites yet. Caller must prove independence/disjoint outputs; explicit synchronous join, copied FP mode, small/failed thread launch serial. |

The arena changes internal descriptor EAs and reserves its whole budget until
sys_memory_init (which requires quiescence). Do not silently enable it for
all titles. Generic free cannot release the arena; only a current token can
retire a live descriptor. The existing allocation path remains the fallback.
Check title EA assumptions, VM protection/watch behavior, memory budget,
CopyPush lifetime and concurrent allocation/free. The allocator bitmap assumes
record mutations remain in the allocator; audit external writers before
enabling. The index removes inactive-record scans but does not yet replace
first-fit placement with a different algorithm.

AUTO builds duplicate generated SPU TUs and their internal edges/tables.
Only selected variants are registered; stable public wrappers dispatch
direct external entry points. The baseline is x86-64 SSE4.1, not pre-SSE4.1
x86. This is not a promise that every external or weak generated TU is
supported. Generator rejects unknown/weak/constructor shapes. Check actual
Windows compiler flags and symbol/registration equivalence. The explicit
legacy AVX2-only build still requires a compatible host. AUTO uses SSE
if the feature/OS check fails.

## Native kernel manifest

Supply the exact generated source paths relative to SPU_DIR, source SHA256,
function names, loop start/entry/exit addresses (strings such as "0x658"),
registered image IDs and mode CAPTURE or NATIVE. NATIVE additionally requires
a captures array of actual replay files relative to the manifest directory.
One entry per original TU; do not combine with another transform of that
same source. For the existing cull TU, turn off P5_SPU_NATIVE_CULL if selecting
its original source in the manifest. Use a fixed ISA for native manifest
replay; AUTO+NATIVE is deliberately rejected until both ISAs can be replayed.
Use CAPTURE with AUTO if desired. The existing MAIN40 switches remain
available. Do not manufacture fingerprints, loop addresses or replay inputs.

Prioritize 6E7DE3E6, A96F7BFC, 3459B086, C2810FE1, B60721C9 using inclusive
native stacks and captured job state. Actual game-generated hot loop bodies
are absent from the repository available for review. This series provides
a generalized selection/replay path, not invented replacements for those
loops. The parallel primitive similarly has no real game call site until
an independent loop is proven; OS-thread creation is only appropriate for
large batches, and a persistent host pool would need separate measurement.

## A/B validation

1. Release, exact same battle 11 command/camera and 1280x720; identical
   draw counts, warmup, host power mode, build identity and symbols.
2. Baseline vs conditional SSE vs direct-bit SSE; exact per-lane references
   across four rounding modes and full existing tests. Check cancellation,
   zero, extended values, denormals, saturation and mixed fallback lanes.
3. Repeat fixed SSE and AVX2 vs AUTO. Verify registration/indirect branch
   behavior and startup guard on a non-AVX2 host or suitable VM.
4. Compare bitmap on/off, then arena on/off separately; memory container
   accounting, exact first-fit placement (index only), stale token, capacity,
   shutdown and concurrent copy/retire. Profile lock/slot/range/commit/copy
   in separate runs. Existing JQ_DESC_ALLOC spans capture whole phase.
5. Run CAPTURE then replay selected hot kernels. Use original lifted path
   for failures. Only parallelize proven independent private buffers.
6. Use PERF=1; compare raw fallback draw/element counters and vertex upload
   bytes/time, shader outputs, geometry, readbacks and guest fences. Do not
   use format guesses or remove shader/layout/primitive safety gates.
7. Reprofile AVX2 separately using native stacks/ETW scheduling information;
   record title/commit/build hashes, CPU modes, per-image run wall vs CPU
   time, audio continuity, job results and actual present cadence.

No additional FPS result is claimed. Native game assets/generated sources,
Windows build/PDB and title-specific loop-state captures are needed to
complete game validation. The new features are experiments, not a reason to
change guest synchronization.

## DMA and compiler follow-up

See [XRD664_DMA_AND_COMPILER_EXPERIMENTS.md](XRD664_DMA_AND_COMPILER_EXPERIMENTS.md) for the six additional experiments and validation constraints.
