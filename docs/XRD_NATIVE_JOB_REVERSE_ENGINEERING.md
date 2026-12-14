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

## Batch 2: 20489 four-influence skinning, 28/28-byte path

The initial 24-byte 20489 smoke case was NOT a valid weighted-input
contract: it supplied only one cache entry and the lift read the second
cache pointer as zero (therefore reading binary/LS contents as palette
data). Its successful return did not establish meaningful skinning.
The new fixture uses both cache entries and a bounded 256-entry palette.
The earlier 20483 validation is unchanged.

### Recovered mode

Slot 0, no secondary output, same source/destination stride of 28.
The parameter block uses the same source/destination EA and vertex
count offsets as 20483 (0x40/0x44/0x5C), with words 0x001C001C
at 0x60 and 0x64. The 256-byte staged parameter block otherwise matches
the previous fixture. CacheBuffer[0] contains a 64-byte matrix;
cacheBuffer[1] contains consecutive 64-byte row-major 4x4 SPU
floating-point matrices. The secondary-output branch is not activated.

| Record offset | Field |
|---|---|
| 0x00..0x0B | Three position float words |
| 0x0C..0x0F | Signed packed 11/11/10 direction |
| 0x10..0x13 | Preserved word |
| 0x14..0x17 | Four unsigned weight bytes in record order |
| 0x18..0x1B | Four unsigned matrix index bytes |

The masks at 0x65B0..0x66A0 and the 0x868/0x910 core recover
indices and weights in this specific order. For each byte weight,
the lift computes CUFLT(weight << 24, 131), then FMA with
0x3B808080 and zero. It does not divide by the sum of weights.
For each matrix component, multiply palette[index2] by weight2;
FMA palette[index3] times weight3; then index1/weight1; then
index0/weight0. Preserve that accumulation order and SPU truncation.
Apply the blended matrix to the position and packed normal using
the exact 20483 transform/normalization/repacking helpers. The
trailing three words remain unchanged. A 256-entry palette covers
every possible unsigned byte index; smaller palettes are explicitly
bounds-checked before each arithmetic batch writes output.

For the 28-byte mode the full GET chunk is 280 vertices (7840 bytes).
As with 20483, the next full GET precedes the current PUT, including
an extra full lookahead at exact multiples of 280. For example
count=284: GET 7840, GET 7840 at source+7840, PUT 7840, PUT 112.
The callback model preserves that ordered transfer footprint and
rejects input/output overlap (including read-ahead), misalignment,
invalid counts, and EA wrap. Callback or index failure after start is
terminal, not a request to execute the lifted job again.

### Differential results

Using the same archived November baseline headers and unmodified
lifted objects as batch 1, Clang 17 AVX2 -O1 -ffp-contract=off:

* 20489: 1024 deterministic cases, 524384 vertices. Counts 4..1024
  including 280/560/840 boundaries and nearby remainders. Full
  256-entry palette, randomized byte indices, first 512 normalized
  weight tuples summing to 255, remaining 512 arbitrary bytes;
  final 256 cases use arbitrary SPU float bit patterns in palette
  matrices. Finite randomized positions, arbitrary packed normals
  and preserved words. Entire 256-KiB synthetic guest arena and
  ordered ordinary GET/PUT event sequence match for every case.
* 20483: regression replay still passes all 512 cases / 263972
  vertices. Both paths also pass an ASan/UBSan-instrumented harness
  and native model linked to unsanitized original lift objects.
* Invalid count, overlap including lookahead, wraparound, and a
  smaller-palette out-of-range index (without output modification)
  have explicit rejection tests.
* Exact local/committed blob IDs: a96 vertex
  4e508fc974cd207ee98aeeec7cf3023e4ed87534, a96 job
  10bde7b5929f356bc3f2081cbc3961c90647deb6, harness
  cef9cafabcc3c5b55379a50c04dd3558fcf1515b, script
  0f516ecd19b606a78512e5d79dd4638b89b5a47b.
  A fresh script run verified all 95 archive checksums and both
  image fingerprints before compiling the original lifts.

| Image | Reference ms (stage+lift) | Native model ms | Ratio |
|---|---:|---:|---:|
| 20489 run 1 | 360.400 | 282.368 | 1.28x |
| 20489 run 2 | 337.260 | 266.238 | 1.27x |
| 20489 run 3 | 374.148 | 291.889 | 1.28x |
| 20489 fresh script | 357.082 | 281.914 | 1.27x |
| 20483 fresh script | 69.045 | 59.213 | 1.17x |

These are isolated synthetic aggregate timings, not a controlled
production benchmark; native takes a predecoded palette and the
reference includes staging. No FPS gain is established. In particular,
the 1.27x ratio does not imply a 2.19x overall throughput improvement.

### Remaining gaps

A separate 32/32-byte synthetic stride probe mismatched the candidate
at vertex 1 and showed repeated input records in later output.
Do not generalize the 28-byte model to 32-byte records; the input
contract of that mode needs investigation, not a guessed correction
of the lift. Secondary-output branches, other source/destination
layouts, other worker slots, descriptor validation and real guest
ownership/coherence are not verified. The archive does not contain
live descriptor or payload captures. Full git clone is still blocked
by DNS; current-runtime native integration has not run. The production
registry remains empty, and no new profile activation is claimed.
PR #63 is independent; its exact arithmetic helpers can be tested
against the same workload replay in a combined test build.

## Batch 3: descriptor-driven replay, tails and context slots

Both native workload models now accept 1..1024 vertices, rather than only
counts divisible by four. They handle exact source/destination aliasing
(in-place) and separate nonoverlapping spans; displaced overlaps still
decline. This is not a relaxation of any production memory-ownership rule.

Observed short GET size is align16(count * input_stride). A full-chunk
path still fetches the next full chunk before publishing the current
chunk, including the unused lookahead at exact multiples. Output is
NOT rounded up: publish the largest multiple-of-16 prefix, then an
8-byte remainder if present, then a 4-byte remainder if present.
The native arithmetic pads the last SIMD batch internally and publishes
only the real records. Example 20489 count=1: GET 32, PUT 16, PUT 8,
PUT 4. Example 20483 count=1: GET 32, PUT 16, PUT 8.

The following Context2 +0x24 selector values were exercised in the
synthetic runner. These are context selector values, not a claim about
actual worker scheduling or the runtime's current slot assignment.

| Selector | Ordinary GET tag | Ordinary PUT tag |
|---:|---:|---:|
| 0 | 3 | 0 |
| 1 | 12 | 1 |
| 2 | 21 | 2 |
| 3 | 0 | 3 |

A new strict adapter, spu_native_xrd_job_plan.h, prepares a native plan
from an immutable 256-byte job descriptor, fingerprint/size, explicitly
supplied selector, side-effect-free range predicate and ordinary-memory
read callback. It models the original cache0/cache1/IO snapshot order,
validates the full aligned/prefetched input footprint and output span,
and decodes matrix/palette byte order before synchronous execution.
The new replay constructs a descriptor and stages the original lift
from that same descriptor, independently of the native decoder.

The adapter accepts only the replayed descriptor geometry:
one 256-byte input-list entry, 64-byte first cache, optional 16384-byte
palette (256 matrices), 24576-byte output region, 8192-byte stack,
32768-byte scratch, 24/24 or 28/28 format words, and zero in unmodeled
descriptor/parameter fields. These exact sizes are synthetic-fixture
constraints, not inferred requirements of every real title job.
The adapter rejects invalid selectors, unknown fields, malformed
ranges, unrecognized formats and displaced overlap before workload
writes. Read-only preparation can decline; once execution starts,
errors are terminal. Exact image verification remains the external
registry's responsibility, not the 64-bit fingerprint check alone.

### Reproducible validation

The existing archive replay script now includes the descriptor adapter.
Clang 17 AVX2 -O1 -ffp-contract=off, unmodified supplied lifts, archived
November baseline headers (not current master). Fresh script verified
95 checksums, and each runner checked its raw fingerprint and byte size.

| Image | Cases | Vertices | Stage + lifted (ms) | Prepare + model (ms) |
|---|---:|---:|---:|---:|
| 20489 | 2048 | 1037083 | 1012.793 | 820.901 |
| 20483 | 2048 | 1039697 | 289.400 | 240.069 |

Every case matched the entire synthetic guest arena and ordered
transfer commands, sizes, addresses and selector-specific tags.
Half of the cases per image used in-place output. Tail counts and
near-chunk-boundary counts were included. Both images also passed
the ASan/UBSan-instrumented harness and native model linked against
unsanitized lifted objects. Negative preflight checks covered unsupported
selector, reserved descriptor field, denied range, nonzero unmodeled
parameter field and 32-byte stride. These are isolated synthetic timings,
including descriptor preparation and palette decode in the native model.
Ratios are about 1.23x and 1.21x respectively; not gameplay speedup.

Committed blobs verified against the exact locally tested files:
- 6e7 job: abee917055969edbf7a8f22302a8cc57d24a9955
- a96 job: 22cd189ba1742e941b6af8c267b9c3ec3c4d4e4e
- descriptor adapter: e2dcd028da84631437c0018aae9f4fc417562405
- harness: 64be74b08503dfabe774a65e91d226a6c9b46050
- script: bb8183ca0f8a2ace84a5914cc21026ac774b15b4

### Unresolved modes and production gate

A separate 20489 32/32 stride probe with eight distinct input records,
identity palette and one nonzero weight showed repeated output records
in pairs. The 28-byte model does not explain that result; do not silently
replace the behavior or label it a confirmed lifter bug. The source
contains a rolling shuffle/load path and a special 32-byte chunk-size
branch, but the actual 32-byte input/output contract remains unknown.

Nonzero parameter word +0x54 enters a different branch. Setting it and
a synthetic +0x6C EA did not produce a validated secondary-output
invocation: small values halted in the lifted path (20489 PC 0x5290,
20483 PC 0x4870). This does not establish the complete flag/EA contract.
Unknown variants continue to decline. Actual live descriptors,
staged parameters, palette data and ordered transfer/channel evidence
are needed to establish which variants occur and how often.

Production registry remains empty; no gameplay bypass, AVX-512 or
FPS claim. Full current-runtime build remains blocked by clone DNS.
The native adapter has no live VM/coherence/publication implementation
and cannot be enabled simply by setting the profile. Prioritize a
bounded real-job capture/replay path before enabling either image.

## Batch 6: image 20484 (3459B0866D6A73E2), rigid 28-byte variant

The December 1 battle trace ranked 20484 above 20483 by summed recorded
run-phase wall time (474.430 ms vs 465.080 ms). This is not exclusive CPU
time or a current-build critical-path measurement. The archive manifest
identifies 20484 as fingerprint 3459B0866D6A73E2, size 26592 bytes.

Direct comparison of the 20483 and 20484 raw images found 26580 identical
bytes (6642 of 6648 identical 32-bit words). The only differing words are
at 0x0, 0x4, 0x8, 0xC (the entry overwrites r2 with different immediate
values), 0x180 (8160 vs 7840 chunk bytes), and 0x218 (24 vs 28 stride
comparison). The lifted C comparison after replacing symbol prefixes
shows the same changes, plus an additional function boundary at 0x1EA0.
The numerical core at 0x830 is shared; this is not a claim that every
possible job mode is equivalent.

The recovered rigid 28/28-byte record is distinct from 20489's weighted
28-byte record:

| Offset | Image 20484 field |
|---|---|
| 0x00..0x0B | xyz position words |
| 0x0C..0x0F | First packed 11/11/10 direction |
| 0x10..0x13 | Second packed 11/11/10 direction |
| 0x14..0x1B | Two preserved words (opaque; no inferred meaning) |

Use the same rigid matrix transform, exact direction arithmetic and
normalization/quantization as the recovered 20483 mode. The input
parameters use the 28/28 stride words, a single 64-byte cache and no
palette or secondary output. The full transfer chunk is 280 vertices
(7840 bytes); short reads are rounded to 16 bytes and tail writes are
16/8/4-byte pieces, with the original lookahead order preserved.

Shared rigid arithmetic and transfer routines now accept the two
explicitly validated strides; the original 24-byte wrappers remain.
Descriptor preparation selects the stride by fingerprint AND raw image
size, independently of the weighted 20489 path. Unknown modes still
decline. Capture reporting and offline replay include the third fingerprint.

### Validation

Clang 17 AVX2 -O1 -ffp-contract=off with the archived November baseline
headers. All 95 archive SHA-256 checksums verified during the attempted
fresh replay script build. The script exceeded the tool execution limit
while recompiling the three lifts. The remaining tests used the already
compiled unmodified lifts (including a newly compiled 20484 object),
with the same compiler flags and archived headers.

| Image | Cases | Vertices | Result |
|---|---:|---:|---|
| 20489 | 2048 | 1037083 | Match |
| 20483 | 2048 | 1039697 | Match |
| 20484 | 2048 | 1059222 | Match |
| Total | 6144 | 3136002 | Match |

The 20484 fixture includes randomized finite positions and matrices,
arbitrary packed directions and preserved words, 1..1024 vertices,
all four Context2 selectors, exact chunk boundaries and half in-place
output. Whole guest arena and ordered DMA commands, sizes, addresses
and tags match. Zero count, displaced overlap, wraparound, invalid
stride and unknown descriptor/parameter shapes are rejected.

The capture round-trip self-test was completed with prebuilt unmodified
lift objects: all 96 synthetic captures (32 per image) matched the
reference and native paths; all six corruption/negative cases classified
correctly. ASan/UBSan instrumented the fixture, capture writer and native
replay; not the original lifted objects. The two existing modes passed
their previous deterministic workloads with unchanged vertex totals.

One isolated unsanitized 20484 run: 337.835 ms staged lifted versus
285.955 ms descriptor preparation plus native model, approximately
1.18x. This is one synthetic aggregate timing, not a paired controlled
benchmark, integration gain or FPS measurement. Shared dynamic stride
dispatch performance has not been separately benchmarked.

Exact committed blob IDs checked against local tested files:
- rigid vertex: c4628cea44a4288ebc9c2a10cb6413e210999240
- rigid job: b652489a930d2f40945b2f2b523321ba1044825f
- descriptor plan: faa45e7156e0598eee7cf7ae12b4c51b235152b3
- differential fixture: 3ae6f2e32589d626990c0c85853cb5193ec12322
- capture replay: f3aa908a6349ee006db9b7c062283713a59a3e53
- replay runner: 0ced393e4c07615df16a6c86cbf054f0d66d98d1
- differential script: c524d0259e09d8550610319ee0a18f2cbd9241cf
- capture report: 8cf2f51906903d50d0d2348336747a90d6c1c26c

The actual title descriptors and ordinary DMA payload captures are still
missing. The capture hook's image pointer and size arguments were checked
against the current spurs_job.c snapshot/staging variables; full
current-runtime Windows build and live capture remain unverified.
The registry still has zero active native replacements. Other strides,
secondary output, live synchronization and per-job CPU costs remain
unverified. The next independent high-cost image is 103
(11C79FF8C1948A26); the 20484 native model does not apply to that image.

## Batch 7: image 103 / release image 152 (11C79FF8C1948A26)

The archive registration table identifies this 55,824-byte fingerprint as
the deferred graphics worker, also registered as image 152 in Release.
Its ABI is Context2 without the kernel-context overlay, context tag 0,
fixed manager table 0x3FB80, entry slot 0x3FB84, service entry 0x3FF10.
This differs from the three previously recovered vertex-job ABIs. Image
IDs alone are not sufficient identity.

The December 1 trace ranked image 103 second by summed SPU run-phase
wall time (560.026 ms, 3310 records). That is historical overlapping
wall time, not exclusive CPU cost or a current critical-path measurement.
The supplied lift has 854 generated function bodies, 107 static MFC
command writes, 156 static tag-status reads, and 68 decrementer reads.
These are source counts, not executed frequencies. Entry at 0 jumps to
0xC970, calls initialization at 0xCA00, then dispatches through 0xC1B8
and finishes via 0xC9C0. The graphics computation and command modes
are not equivalent to the packed-vertex models.

### Narrow recovered flag-publication mode

The synthetic reference reaches the 0xC340/0xC390 path with a 256-byte
descriptor, two consecutive staged IO entries of 192 and 64 bytes,
8192-byte stack, no cache, scratch or separate output region, and
fixed manager interface. The first block has word +0x14 equal to 1
and an odd flag word at +0xBC; all other bytes are zero. The second
block contains an aligned 32-bit guest base EA at +0x00, with all
remaining bytes zero. These are deliberately restricted fixture
conditions, not a claim about the full graphics descriptor.

The lifted path clears bit zero of the flag, then performs exactly
one ordinary four-byte PUT of that big-endian word to base EA + 188,
with the Context2 tag. It completes at the job return sentinel.
The purpose of the flag in the actual title protocol is not yet
established. The new replay-only model calculates that output
directly and rejects every unmodeled field, incompatible ABI, invalid
tag, and out-of-range or wrapping destination. It uses an already
captured LS snapshot for validation; it is not a live VM dispatch
implementation.

The other branches remain open, including the 1104-byte PUT at
0xC2F4 onward, the data-dependent path at 0xC448, the tracing-related
manager initialization/finalization paths, and the graphics math and
command construction they reach. No assumption is made that the
flag-publication branch represents the performance bottleneck.

### Tests

All 95 archive checksums verified. The 103 lift was compiled unchanged
with Clang AVX2 -O0 -ffp-contract=off for this batch. The three older
unmodified lift objects were reused at their prior -O1 settings.
The new fixture, candidate and replay were built at -O1 with the
archived November baseline headers, and instrumented with ASan/UBSan.
No end-to-end fresh four-image script build was run in this environment;
the same regression logic ran with those compiled lift objects.

- 1024 deterministic flag-publication cases matched the complete
  synthetic guest arena and exact command, EA, size and tag; all 32
  DMA tag values were exercised. This does not establish that all 32
  values occur in the live title.
- Four decline checks per case (invalid tag, unexpected first-block
  field, unexpected second-block field, destination wrap) passed.
- The three previous vertex workloads still pass all 6144 cases /
  3,136,002 vertices. The 1024 flag cases are separate; they are
  not additional vertices.
- 128 synthetic capture round trips matched, including 32 for 103.
  Replacing the diagnostic image ID with 152 while retaining the
  identical fingerprint passed. Seven negative replay classifications
  passed, including an invalid captured graphics ABI tag. The runner
  now attempts the original lift for supported 103/152 recordings,
  and declines native execution if the narrow flag shape does not
  match. Unsupported channel paths can still fail reference replay.

Exact tested/committed blobs:
- ack model 6c7e46249ae0a7d9d410af081ccc9b1c8e52478e
- fixture c764bed4a09eed67d193b52689032ed7a204bc9d
- replay 4a665a8c6b818c07e4544a582a131e5ff77197eb
- replay script 265b6ebf2476175e29ac3cd5cc150707af50540a
- differential script d17647aa6f7bdd4696e9fa36b028f6764fa95ada

There is no timing claim for the narrow mode, and no new live-job
replacement or FPS claim. The production registry remains empty.
The next evidence required for the deferred graphics worker is actual
103/152 captures with full staged descriptors and ordered DMA payloads.
The capture instructions include both registration IDs. Image 20493
( B60721C9C1AA64F2 ) and 20482 ( C2810FE1F32B0D47 ) remain other high-cost
targets; their native algorithms have not been validated in this batch.

## Batch 8: B60721C9C1AA64F2 (20493) transform-publication mode

The XRD archive's original image is 18,320 bytes. Its SHA-256 is
f7ba81dd2e79a1e392eebd8be29f1484175a0085e623d95008e097b851915c61.
Appending 112 zero bytes to that binary reproduces the SHA-256
c0656986a0311f364fabf3144ca4f13594d183205af5a2fba2f37afcc98fac65
of NPEB02436 prescan region 24594 (18,432 bytes), with matching
16-byte identifier. Verified from the supplied Release registration
manifest, not a live submitted Release descriptor. Its actual job
length/fingerprint and ABI must still be captured before declaring
the native implementation applicable to Release.

### Recovered workload

The Context2 CRT enters at 0x37E8, initializes at 0x3878, then runs
0x28D8. The staged input list is converted into LS pointers around
0x3718; the main path checks first-block +0xBC bit 2 and +0x14, then
calls the transform/DMA routine at 0x30. Additional branches around
0x2B58, 0x2CC4, 0x2F74 and 0xBC0 are not replaced.

The new model is a complete single-transform publication mode, not
instruction-by-instruction execution. The strict fixture uses:

- 256-byte descriptor; input DMA list with 192-byte and 112-byte
  entries; 512-byte IO region; 8192-byte stack; no cache, scratch,
  separate output, in/out flag or descriptor user extensions.
- Context2 + kernel overlay flags 3, selector 0, default manager
  interface at context+0x30 and service 0x3FF10.
- First input block +0x14 = 1, +0xBC = 4 or 20 (decimal);
  all other bytes zero. Second block +0x20 = first block's guest EA
  and +0x24 = transform base EA, all other bytes zero.
- Both EAs aligned to 16 bytes, disjoint, with full transfer spans
  in range. Initial 16-byte transform metadata all zero.

The 48-byte transform input consists of three BE 16-byte vectors:
translation, quaternion (x,y,z,w), and scale. The lift doubles
quaternion components using FA, constructs the diagonal and
off-diagonal terms using FM/FMA/FNMS in the exact lifted order,
then scales the three rows and inserts translation with homogeneous
W = 1. The native model uses direct vector-valued matrix arithmetic,
with no SPU register file or LS in execution. It neither renormalizes
the quaternion nor substitutes ordinary host floating arithmetic.

All five ordered ordinary DMA transfers in the supported mode:

| Order | Command | Guest address | Bytes | Tag |
|---:|---|---|---:|---:|
| 1 | GET | transform base + 192 | 16 | 3 |
| 2 | GET | transform base + 144 | 48 | 4 |
| 3 | PUT | transform base + 80 | 64 | 6 |
| 4 | PUT | transform base + 16 | 64 | 6 |
| 5 | PUT | first input block EA + 188 | 4 | 0 |

The two matrices are identical in this no-parent mode. The final
control word clears mask 0x14. A parent/dependency metadata value
outside the tested all-zero block is rejected before any PUT;
this is terminal in the replay model, not authorization to reread
live guest inputs or replay after effects. The full dependent
transform, child lists, other control bits, and other descriptor
and ABI shapes require separate recovery and actual captures.

### Verified fresh build

```sh
sh tests/run_xrd_b607_transform.sh /path/to/extracted/archive
# Optional header-source root for reproduction:
sh tests/run_xrd_b607_transform.sh /path/to/extracted/archive /path/to/baseline-source
```

Local fresh script execution verified 95 SHA-256 manifest entries and
the 18,320-byte image fingerprint, compiled the unchanged original
lift with Clang 17 AVX2 -O0 -ffp-contract=off, and compiled the new
test/adapter/model with -O1 and ASan/UBSan. The historical November
baseline-source headers were used. The reference object was not
sanitizer-instrumented. The minimal reference runner accepts ordinary
GET/PUT and synchronous completed-tag reads; other channels and
manager service calls fail. No such unsupported path occurred in
the passing fixtures. This is not a full runtime or Windows build.

Results: 2,048 deterministic cases (1,536 randomized finite TRS
patterns and 512 arbitrary SPU single bit patterns), both control
flag values, randomized aligned EAs. All 10,240 ordered DMA
command/address/size/tag records and every byte of the 1-MiB isolated
guest arena matched. Three descriptor/ABI/parameter declines per
case, and separate range, alignment, overlap, flag and dependency
metadata rejection checks passed. No publication occurs for the
nonzero metadata rejection. Exact tested local Git blobs match:
```
runtime/spu/spu_native_xrd_b607_transform.h 92de15afcae5687521dba653d6a3af0c65f6126c
tests/test_xrd_b607_transform.c             47a57e07d897bca9aaebf0fd4a05e143f8825521
tests/run_xrd_b607_transform.sh             4dcb0ce3730f74a87550c67e9d7282f19ac37961
```

No comparative timing is claimed: the reference was built at -O0
for correctness testing. The four previous workload fixtures were
not rerun in this batch. This is a standalone differential test;
the general SPURCAP1 replay executable has not yet been extended
for this fifth fingerprint. The production registry remains empty.
The full clone attempt still fails DNS, so current-runtime and
Windows integration remain unverified.

### Video target is a separate execution contract

The supplied embedded SPU ELF includes literal identifiers CRI
DCT/PS3SPU Ver.2.043, CRI MPV/PS3SPU Ver.2.106, and Sofdec2.
The XRD and Release spu_workloads.c register the embedded image as
ID 1, fingerprint 508027084E0313BE and .text fingerprint
1576D649873C45DF, at guest entry 0x3050. It is not an ordinary
SPURS JQ job. Adding ID 1 to the existing job-capture filter does
not capture that persistent thread: it needs a separate thread
protocol/entry-state and frame-payload capture with mailbox and
DMA semantics. No video algorithm replacement was attempted in
this batch. Do not assume the transform model accelerates movies.

## Batch 9: complete the B607 offline capture pipeline

The interrupted batch 8 commits were already present at
70262978dabd2359b56c994f043d29299cdf5e26. This batch extends
the common reference/native capture replay to image 20493's exact
fingerprint and size, using its own descriptor guard and transfer
sequence. The registry remains empty. No new arithmetic or live
activation is claimed.

Fresh targeted regression:

    python tests/run_xrd_capture_replay.py EXTRACTED_ARCHIVE --only-20493 --self-test --sanitize --headers HEADER_SOURCE_ROOT

Clang 17 AVX2, original B607 lift -O0 -ffp-contract=off, native/fixture/
recorder/replay -O1 with ASan/UBSan. Header root was the November
baseline-source from the supplied 20261120 archive; helper blob
e6da3cc54321292a34d377724b80c76ee4cc0b35, context blob
44bb28a54d5495cfeed323844ee48083f5e6f061. All 95 archive checksum
entries verified. The original lift object was not sanitizer-instrumented.

- All 2048 B607 differential cases and 10240 ordered DMA events
  passed with capture enabled. The capture-disabled fixture also
  passed separately.
- 32 captures generated by the actual committed capture writer
  (stride 63 samples both flag values and finite/arbitrary TRS bit
  patterns) matched both unchanged lifted reference and native output.
- Seven negative cases passed: corrupt PUT, changed channel value,
  incompatible ABI, flagged capture, staged binary corruption,
  truncated file and nonzero metadata after successful reference replay.
- Synthetic diagnostic ID substitution from 20493 to 24594 passed
  with unchanged fingerprint/size. It does not establish the actual
  Release submission identity.
- A byte-by-byte perturbation probe of the first 16-byte metadata GET
  in one synthetic transcript preserved the reference output for 12
  byte positions, but changing offsets 4..7 changed the channel path
  or caused a halt. The all-zero native guard remains unchanged:
  the probe does not establish the complete metadata contract.
- The standalone mode builds only B607; the full five-image mode is
  source-reviewed but not compiled in this batch. The four earlier
  image suites were not rerun. No Windows/current-runtime integration
  or real capture, no benchmark or FPS claim.

Exact local tested and committed blobs:
```
tests/replay_xrd_capture.c                  f59ead367e2d327ef51c928e588ee6462af23345
tests/test_xrd_b607_transform.c             496ffcf0354c2051c779b09d21c5cd0e94f906fd
tests/run_xrd_capture_replay.py             365208db820cc9ef3801ff3ff3fff4608e514f48
runtime/spu/spu_native_xrd_b607_transform.h  92de15afcae5687521dba653d6a3af0c65f6126c
runtime/spu/spu_job_capture.c              1f1f759d89965a3603182c63d5b04e526f10fdb0
runtime/spu/spu_job_capture.h              f70d6c4a87f51d72a5d10686a00c014434910e3c
tools/xrd_native_capture_report.py         8cf2f51906903d50d0d2348336747a90d6c1c26c
```

Next independent workload: image 20482, C2810FE1F32B0D47 (25,696
bytes). Initial source inspection shows a different parameter-layout
path: a second matrix source read through the IO pointer, stride
comparison at parameter +0x62, 8192-byte scratch partitioning and
tag selection from a table. Do not apply the existing 24/28-byte
rigid model without new differential evidence. The 20493 dependent
transform and the embedded video thread protocol also remain unresolved.

## Batch 10: C281 image 20482, reference-only recovery

The supplied registration source maps C2810FE1F32B0D47 to 0x5002
(20482) with Context2 and selector zero. Raw length is 25,696 bytes.
Entry transfers to 0x5140, calls CRT initialization at 0x51D0 and
the main routine at 0x30. The descriptor's input list is converted
into staged pointers around 0x3008. The transform code reads both
the IO matrix and a second matrix through the cache pointer. It also
contains packed-direction conversion, normalization, rolling shuffle
buffers, and a branch to an additional processing path around 0xCE0.

The synthetic reference fixture has a 256-byte descriptor, one
256-byte IO block, one 64-byte cache matrix, 32 KiB scratch,
8192-byte stack, no separate output allocation, Context2 flags 3,
selector 0 and default manager interface. IO words +0x40/+0x44
hold source/destination EA, +0x5C the count, and +0x60/+0x64 both
hold 0x00100010 in this experiment. These are synthetic choices,
not a recovered live descriptor contract.

The standalone probe tested the hypothesis that four float words
per 16-byte record could be published by applying the two matrices
to XYZ in sequence, discarding the fourth input word. First-stage
arithmetic uses y*m1, FMA(x,m0), FMA(z,m2), then FA(m3);
second stage uses y*c1, FMA(x,c0), FMA(z,c2), FMA(w,c3).
Noncommuting scale/translation experiments confirm both matrices
participate in the output and establish their observed order for
the initial records. This does not explain all packed-direction
or rolling-buffer effects.

For the tested 16/16 geometry, the ordinary DMA footprint was
fully recovered: up to 512 records per 8192-byte chunk, a full
lookahead GET before the current PUT even at exact multiples of
512, GET tag 3 and PUT tag 0, with the short PUT publishing only
the requested records. Separate buffers and exact in-place
buffers were both exercised. The 20- and 24-byte synthetic strides
instead select the 8160-byte chunk branch; those modes were not
validated. Synthetic nonzero +0x54 enters another transfer path
and is not a recovered secondary-output contract.

### The position-only hypothesis was falsified

Fresh archive-backed regression (Clang 17, AVX2, original lift
-O0 -ffp-contract=off; fixture, capture writer and replay at -O1
with ASan/UBSan, November baseline-source headers):

- 95 archive manifest checksums verified; exact C281 fingerprint checked.
- 2048 original lifted jobs completed with 1,047,499 input records,
  including 512 cases with arbitrary SPU single bit patterns.
- 6110 ordered DMA records matched the test-only hypothesis's
  command/address/size/tag sequence in every invocation.
- Whole 1-MiB guest-arena comparison: only 11 matched and 2037
  mismatched. These are NOT native differential passes.
- First failing zero-based case 5: count 7, in-place, output byte
  offset 0x50, lifted word 0x4014C137, hypothesis word 0x4000D85C.
  The original lift is unchanged in the regression. Separate
  diagnostic source instrumentation showed the next rolling
  batch differs from the simple independent-record interpretation.
  The reason is not yet established; do not claim a lifter bug or
  assume this synthetic layout occurs in the title.
- The failing arithmetic is retained only in tests as a negative
  control; no C281 runtime kernel or registry entry is added.

### Reference-only capture replay

```sh
python tests/run_xrd_c281_probe.py EXTRACTED_ARCHIVE --self-test --headers HEADER_SOURCE_ROOT
python tests/run_xrd_c281_probe.py EXTRACTED_ARCHIVE CAPTURE_DIRECTORY --headers HEADER_SOURCE_ROOT
```

The first command freshly builds the supplied lift and runs the
negative-control experiment, records the first 32 synthetic jobs
using the existing SPURCAP1 capture writer, then restores each
snapshot and checks the original reference channel sequence, DMA
operands and PUT bytes. All 32 reference-only replays and five
negative classifications passed (changed PUT, changed channel
value, flagged file, staged binary corruption and truncated
file). Capture-disabled sanitizer fixture also passed the same
negative-control totals. The reference executable returns a
distinct reference-matched status (5), never a native match.
It rejects unsupported channel and completion paths; recorded
reads are the oracle. No real guest state or live scheduler
is modified.

This is a separate targeted runner to avoid rebuilding or changing
the five prior image replay paths. The ordinary capture file
format and runtime hooks are unchanged. The exact tested and
committed files are:

```
tests/replay_xrd_c281_capture.c adf68b1d9ca31fe0b3ceac7a02c55c6d6184cfda
tests/test_xrd_c281_probe.c     1a969dbed027a518a2bf93e2969626565d592297
tests/run_xrd_c281_probe.py     fc975c5bda1023ac2b4f36ce52f15fcb09c5eb96
runtime/spu/spu_job_capture.c  1f1f759d89965a3603182c63d5b04e526f10fdb0
runtime/spu/spu_job_capture.h  f70d6c4a87f51d72a5d10686a00c014434910e3c
```

No other fixture was rerun in batch 10. Full current-runtime Windows
build remains unverified (clone DNS unavailable), and real gameplay
payloads remain missing. Do not count 20482 among native workload
models. The registry remains empty and there is no timing or FPS
claim. Capture real C281 descriptors, parameter words, both
matrices and DMA transcripts to resolve its actual formats before
continuing the native algorithm.

## Batch 11: actual staged native JQ implementation

The recovered 20489 (weighted 28-byte), 20483 (rigid 24-byte) and
20484 (rigid 28-byte) modes now have executable runtime dispatch entries,
not just standalone replay models. Other images and unsupported modes
remain lifted. This is an experimental intermediate integration: it
retains the original job allocation, staging, halt boundary and teardown,
rather than bypassing the SPURS manager lifecycle.

### Enable in a test build

Reconfigure/rebuild the runtime and title with the usual game settings plus:

    -DPS3RECOMP_XRD_NATIVE_JOBS=ON

Then in the launch shell:

    $env:SPU_NATIVE_XRD_EXPERIMENTAL = "1"
    $env:PS3RECOMP_XRD_OPTIMIZE = "1"
    $env:SPU_NATIVE_XRD_STATS = "1"

Individual overrides: SPU_NATIVE_XRD_20489, SPU_NATIVE_XRD_20483,
SPU_NATIVE_XRD_20484. An explicit 0 disables that entry; an explicit 1
enables it even if the XRD profile is off, but the experimental master
gate must still equal 1. The CMake option defaults OFF. The profile
alone does not activate experimental jobs. Do not enable the replay
capture or phase/PC/DMA diagnostics when measuring this path: these
observations use the original lift. The first two outcomes for each
fingerprint/status and (with stats enabled) each 4096th outcome are
logged as [xrd-native] completed/declined/failed.

### Runtime contract

- Only resolved immutable queue snapshots enter the staged dispatch.
  Full-image SHA-256 verification is independent of the dispatch
  fingerprint; per-thread positive caches retain and compare all bytes.
  No copyrighted game binary is embedded in the repository.
- The recovered exact descriptor, Context2 geometry, ABI and selector
  must match the already-staged job. Parameter and palette snapshots
  come from actual staged LS, not a second guest read. Writes may not
  overlap the binary, descriptor or staged input/cache source ranges.
- Ordinary RAM is restricted to 0x10000..0x0fffffff; VirtualQuery checks
  every covered region, rejecting uncommitted or protected pages.
  This is not ownership proof. The original queue ownership/lifetime
  contract remains required, including concurrent consumers.
- Synchronous GET/PUT callbacks use private LS scratch and the real
  MFC submission engine, not direct guest-memory writes. This preserves
  the existing reservation invalidation, publication hooks and transfer
  ordering. The native handler enters spu_run_with_halt; successful
  execution uses the existing return sentinel and the unchanged
  manager completion path. Decline is allowed only before native
  execution. A transfer/execution failure is terminal, with no lifted
  retry after a possible publication.
- The original 256 KiB LS and register context remain allocated and
  staged in this intermediate path. Instruction-level execution of
  the accepted workload is bypassed. The additional scratch copies,
  SHA/cache validation, and page queries need real performance testing.
  The pre-staging registry remains empty.

### Tests and limitations

Fresh command:

    sh tests/run_xrd_native_runtime.sh EXTRACTED_ARCHIVE HEADER_SOURCE_ROOT

Clang AVX2, unchanged archived lifts compiled at -O0; staged adapter and
test fixture at -O1 with ASan/UBSan. Archived November baseline-source
headers were used. This links the actual staged adapter but mocks the
RAM/MFC transport and halt driver; it is not a full runtime integration
test. 192 primary differential cases passed: 20489 30,497 vertices,
20483 30,688 vertices, 20484 33,332 vertices, total 94,517. Whole-arena
bytes and ordered command/EA/size/tag matched. Tests include four
selectors, count/chunk boundaries, in-place output, and arbitrary
palette/packed words. Per image five preflight declines and one
injected transfer failure after an earlier PUT passed. SHA-256 known
vector, image mutation, master gate disabled, per-image disable and
individual enable with profile off passed. The last override repeats
the 64 image-20489 cases.

Verified source blobs: staged adapter a378ae90693923fc605eadfe177655b76a4823d0;
identity fa9adef236ae0e1634abd23280fff2750a48e885;
test 761a4546d432ba49398d0c5fcd8d9ac6807db2a1;
runner 53ef0959cc8b7d79f7142e4c06b273ece89fdedf.
Current-runtime full build, real guest RAM/MFC behavior, Windows
integration, gameplay descriptor acceptance and FPS are unverified.
No current checkout could be cloned in the test environment. Do not
treat the experimental entries as complete replacements for all modes.
Next: build this branch on the actual title, measure completed versus
declined counts and compare output/gameplay with the lifted baseline.
Only after that remove remaining staging overhead and extend modes.
