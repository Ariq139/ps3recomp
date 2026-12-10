# XRD native job reverse engineering, batch 1 (2026-12-10)

## Scope and source integrity

Source: user-supplied XRD664-SPU-images-and-lifts-20261210.zip.
SHA-256: 1bf199efa3f1fce388a7b9b2b7552ef738fcb1ee4d7f3765603e270cd53d3d3c.
All 95 manifest checksums and 17 available raw job fingerprints matched.
The archive contains 23 job lifts (six have no raw binary), registration
metadata, and no live descriptor/input captures or per-job execution timing.
The raw binaries and generated lifts are not committed to this repository.

## Image identities and status

| Image | Fingerprint | Size | Recovered |
|---|---|---:|---|
| 20489 | A96F7BFCEB376D57 | 29408 | Weighted matrix processing, CRT 0x5EA0, candidate core 0x910; one synthetic successful GET/PUT invocation. Matrix-table and weight/index layout not yet verified. No native implementation. |
| 20483 | 6E7DE3E6FC4F280F | 26592 | CRT 0x5470; core 0x830 packed 24-byte path; native SIMD arithmetic and replay-only job-level transfer model. Other modes unresolved. |

Both use the registered Context2 ABI with context tag 0 (worker-slot
selector) and manager entry 0x3FF10. The lifts contain data-dependent DMA
and alternate paths; static instruction/channel counts do not establish
dynamic execution cost. No claim that these are the most expensive images
other than the supplied priority observations.

## 20483: observed synthetic 24/24-byte, slot-0 invocation

The fixture sets a single input DMA-list entry (256-byte parameters),
one cache entry (64-byte second matrix), no requested secondary output,
and separate nonoverlapping input/output buffers. The synthetic context
uses 1024-byte-aligned regions and the manager-return sentinel 0x3FF00.
Offsets below are relative to the staged parameter block:

| Offset | Observed meaning/value |
|---|---|
| 0x00..0x3F | Row-major 4x4 transform, 16 BE SPU floating-point words |
| 0x40 | Source EA |
| 0x44 | Destination EA |
| 0x5C | Vertex count |
| 0x60 | Fixture word 0x00180018 |
| 0x64 | Fixture word 0x00180018 (source and destination stride 24) |

Other bytes are zero in this fixture. The second matrix is identity.
The 24-byte record consists of three position words, two signed packed
11/11/10 direction words, and one preserved word. The fixture proves only
the externally visible output of this configuration. The second transform
and local scratch output in the lift are not modeled by the candidate;
their use in other modes must be recovered before enabling dispatch.

For each four-vertex SoA batch, compute the row-vector position transform
with the original order: multiply y by row 1; fused add x times row 0;
fused add z times row 2; add row 3. For direction words, sign-extract each
field, convert from signed fixed point with the image's precise scale and
bias, transform with the zero translation term, and normalize using the
four-component squared sum, FRSQEST/FI and the same Newton refinement.
Quantize with the image's exact scale/bias and signed conversion; pack
11/11/10 fields. Preserve the trailing word. The refinement constant is
0x3F800001, not 0x3F800000; an earlier candidate using 1.0 produced a
one-unit packed-component mismatch at random case 302 in an initial
512-case smaller-count experiment.

Native arithmetic uses existing vector floating-point semantics helpers
(including their AVX2 implementations), not a register array, instruction
dispatch, or LS. The replay model converts endian words in two bounded
chunk buffers and invokes the arithmetic directly.

### Transfer contract

For counts below 340: one ordinary GET, tag 3, and one ordinary PUT,
tag 0, of count*24 bytes. For counts >= 340: full GET chunks are 8160
bytes, including a full lookahead chunk for a short OR zero remainder.
PUT sizes are limited to the actual output count. The next GET precedes
the current PUT. For 340 vertices the event order is GET 8160, GET 8160
at source+8160, PUT 8160; the second read is outside the logical vertex
count and must be included in preflight. For 344 vertices the last PUT
is 96 bytes. This behavior is retained in the callback model, not
silently optimized away. Overlapping input read footprint/output,
unaligned EAs, invalid counts and wraparound are rejected before callbacks.

## Validation

Run from the checkout on AVX2-capable Linux with Clang and Python 3.9+:

```sh
sh tests/run_xrd_native_jobs.sh /path/to/extracted/archive
# Optional explicit header root, for historical reproduction:
sh tests/run_xrd_native_jobs.sh /path/to/extracted/archive /path/to/baseline-source
```

Both original lifts are compiled unchanged. The reference runner uses
synthetic staged LS, a bounded trampoline, synchronous ordinary GET/PUT
and tag status, and a deterministic zero decrementer; unsupported channel
operations and unknown indirect destinations fail. It is not a substitute
for the integrated emulator scheduler, coherence, DMA, or manager.

Local compilation: Clang 17, -O1 -mavx2 -ffp-contract=off. GitHub checkout
DNS failed. The available historical headers came from the user's
2026-11-20 parallel/autolift archive (baseline-source). Git blob IDs:
spu_helpers.h e6da3cc54321292a34d377724b80c76ee4cc0b35,
spu_context.h 44bb28a54d5495cfeed323844ee48083f5e6f061.
Current master headers have different blob IDs; full checkout compilation
and integration validation remain outstanding.

* 20489: one synthetic four-vertex invocation reached manager return,
  exactly one expected GET and PUT, and no changes outside the output.
  This is a smoke test, not native equivalence.
* 20483: 512 deterministic synthetic cases, 263,972 total vertices per
  run, 4..1024 vertices, chunk-boundary cases, randomized finite positions,
  matrices and all-bit-pattern packed direction/preserved words. Each
  case matches ordered transfer addresses, sizes, tags and commands
  (via reference events), and every byte of the isolated guest arena.
  Three invalid-input rejection cases verify no callback starts.
* Multiple fresh AVX2 runs passed. Tested kernel, model, harness and
  script blobs match their committed versions. No original game data
  is included in these changes.

### Isolated timings (not title performance)

Each timing sums the same 512 cases; reference includes synthetic
context/LS staging and lifted execution, candidate includes endian
conversion, native math and modeled memory callbacks. Input creation,
comparison and fixture reset are excluded. Reference first, native
second; not a controlled integration benchmark.

| Run | Stage + lifted (ms) | Model (ms) |
|---|---:|---:|
| 1 | 72.312 | 63.579 |
| 2 | 70.942 | 59.574 |
| 3 | 75.461 | 66.045 |
| Final script | 71.526 | 60.798 |

These show roughly 1.14-1.19x isolated ratios, not full game speedup.
The native model still uses exact helper arithmetic and required
snapshots; AVX-512, deeper arithmetic optimization and integration
overhead have not been measured. Baseline 13.73 FPS, 30 FPS target:
about 2.19x total throughput or 54.2% lower frame time. No achieved
FPS claim.

## Activation blockers

The production fingerprint registry remains empty. Do not activate
20483 under the global profile or individual override on these tests.
The next gates are real title descriptors and staged input, exact ordered
DMA/channel traces (including nonzero slots, errors and secondary outputs),
full current-runtime build/replay, validation of all observed formats,
actual guest-memory ownership/coherence/publication, and per-image
production timing. 20489 is still the priority for complete algorithm
recovery. Its weighted matrix path requires exact index/weight and matrix
table recovery. No unsupported image is silently treated as a native job.
