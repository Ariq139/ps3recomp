# XRD664 A96 image 20489 — geometry follow-up

Stacked on #58 and #59. No original generated game sources, game defaults
or guest ordering are changed. Keep the tree cleanup PR separate.

## Local manifests

Generate the capture manifest in an ignored local work directory:

    python tools/prepare_spu_20489_experiment.py --source <spu_recomp.c> --output <work> --mode CAPTURE

| Loop | Start | Entry | Exit | Interleave GPRs |
| --- | --- | --- | --- | --- |
| geometry1 | 654 | 658 | 1324 | 103,104 |
| geometry2 | 2DFC | 2E00 | 3AD0 | 103,104 |
| cull1 | 16A0 | 16A0 | 19C8 | 38,39 |
| cull2 | 2538 | 2538 | 2860 | 39,38 |
| divide1 | 320 | 320 | 348 | — |
| divide2 | 3A0 | 3A0 | 3C8 | — |
| divide3 | 2300 | 2300 | 2328 | — |
| divide4 | 2388 | 2388 | 23B0 | — |
| divide5 | 2BB8 | 2BB8 | 2BE0 | — |
| divide6 | 2C60 | 2C60 | 2C88 | — |

All addresses are hexadecimal. Use --loops to choose a subset. Configure
P5_SPU_VERIFIED_LOOP_MANIFEST with the generated manifest, fixed ISA and
legacy loop/culling options disabled as in #58. Capture one invocation per
process using SPU_KERNEL_CAPTURE_SCOPE=outlined, SPU_KERNEL_CAPTURE_IMAGE=20489,
SPU_KERNEL_CAPTURE_PC=<entry>, and SPU_KERNEL_CAPTURE_PREFIX=<work>/<loop>/<name>.
Collect distinct real inputs. Store corpora under loop-name subdirectories.

Generate the NATIVE manifest with --mode NATIVE --captures <corpus-directory>.
For the large loops select --features masks fusion loads arithmetic pair,
individually or combined. --interleave enables #59's invariant mask clone
for geometry and culling loops, --division selects the guarded division
algorithm for the six small loops. For masks/fusion, pass --image with the
exact local 29408-byte job; it is SHA-pinned. The generator previews chained
outlines and creates local plans and manifest only. No plan, binary or
capture is committed here. Build-time replay freezes plan bytes and checks
the exact regenerated native variant with the real capture corpus.

## Transformation constraints

- Predict fixed-address masks from the local image; compare the actual GPR
  to the expected 16 bytes before any predecoded SIMD or word permutation.
  Immediate controls are also recognized. Normal SHUFB remains fallback.
- Sink complementary SHUFBs to their OR only when both original operands
  and controls remain available and both temporaries are dead before a
  later overwrite within the same block. Do not cross labels, unknown
  statements, stores or branches. Complete pairs of words use unpack;
  other masks use predecoded byte shuffles. Nonmatching controls recompute
  the original pair.
- Reuse identical fixed LS addresses only while the loaded GPR survives
  and no store/barrier intervenes, with the existing private-LS gate.
  Replay v1 lacks ownership information; isolated loads replay models the
  private job context and rejects IRQ/policy states. Live ownership and
  possible external DMA still need integration validation.
- Zero addend FMA/FMS can use FM only after a local proof of the zero
  vector; repeated identical ROTQMBY can reuse a live result. Adjacent
  FMA pairing uses the existing dependency-checked helper. No fast-math.
- The division algorithm recognizes only the exact seven-GPR loop. A
  one-hot preferred mask, other mask words equal or zero, and aligned
  divisor words exclude cross-word carries until the final iteration.
  Compute capped quotient digits, including zero divisor, and preserve
  all seven modified GPRs, including final compare/subtract/OR and full
  128-bit shifts. On any rejected state use the original promoted loop.

## Validation and benchmark

Run tools/test_spu_geometry_opts.py, tools/test_outline_spu_loop.py,
tools/test_spu_interleave_outline.py and the existing CMake/replay tests.
The new test covers conservative barriers, exact loop matching, profiling
insertion, seven-GPR division parity, pack guard and zero-addend FP parity.
The independent arithmetic model passed 100,000 randomized guarded
division vectors; that is not a compiled-runtime test. The actual Windows
captures and checkout were unavailable in the review environment.

Build with profiling only to establish activation. Geometry sites count
emitted call sites (both cloned variants where present), not dynamic
instructions. Division reports original guest iteration count on its fast
path. Mask mismatch rates are not yet counted per site. Compare replay
ns/call and native text size, then same-scene image time/job, frame times,
audio gaps, and rendering. Benchmark features separately before combining.
Keep defaults unchanged and do not merge until real replay and the game
build pass. No speedup or FPS claim is made.
