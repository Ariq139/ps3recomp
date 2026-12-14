# XRD664 combined native workload replay (Batch 14, 2026-12-14)

## Implemented

The earlier double-precision triangle classification candidate was useful
for identifying the workload but was not bit-exact. Keep it as the
stage-isolated comparison baseline. The new offline combined replay uses
the existing SPU arithmetic helpers and the recovered projection/culling
order instead. The index DMA loop now accepts either classification
implementation without changing its transfer schedule.

- Only affine source matrices/palettes are accepted: the fourth column
  must be exactly (0, 0, 0, 1). Non-affine inputs are rejected before
  starting any vertex transfers. All 400 captured inputs satisfy this
  restriction, including all 13,792 weighted palette entries.
- The weighted image uses a constant 1.0 for the fourth translation
  component, not the truncated sum of quantized weights. Evidence in
  staged image 20489: 0x880 loads 0x3f800000; 0xb94 stores it via the
  pointer to stack+144; 0xbd4 reloads it; 0xc04 stores it at stack+400;
  0xc2c, 0xc8c and 0x102c reload it for the final add at 0x1058.
- Projection evaluates Y multiply, X fused multiply-add, Z fused
  multiply-add, and translation. Reciprocal uses FREST/FI and
  refinement with 0x3f800001. Clip tests use strict interior
  comparisons with abs(W); the near override uses -2*Z > W.
- The orientation calculation subtracts the first corner, rounds
  one product, then uses a fused product/subtract. In image 20489
  the shuffle masks at 0x66e0..0x6700 identify the three corners;
  the arithmetic at 0x1844..0x18c4 identifies the subtraction base
  and product order. Do not reassociate these operations or discard
  degenerate triangles geometrically: truncated SPU arithmetic can
  produce nonzero results even for coincident projected points.
- Compose vertex generation, clipping, index compaction and command
  construction. Only staged parameters/matrices and recorded GET
  payloads are model inputs. Generated vertex PUT bytes feed the
  clipping stage; the generated kept count feeds packet construction.
  The original PUT payloads are comparison oracles.
- Select the offline workload by matching captured fingerprint and
  size, not diagnostic image ID. This permits replay of a matching
  Release alias if a capture is supplied. It does not establish raw
  image identity or Release compatibility.

## Captured differential results

All four workloads now match every captured vertex/index PUT byte,
ordered ordinary DMA command, guest address, length and tag, plus
all semantic RSX packet words and rounded packet lengths.

| Image | Captures matched | Vertices | Input indices | Kept indices | DMA records | Packets |
|---|---:|---:|---:|---:|---:|---:|
| 20482 | 100/100 | 26,367 | 81,873 | 29,895 | 769 | 142 |
| 20483 | 100/100 | 123,820 | 513,090 | 74,721 | 1,463 | 100 |
| 20484 | 100/100 | 184,781 | 522,567 | 77,202 | 2,121 | 100 |
| 20489 | 100/100 | 65,451 | 219,570 | 105,477 | 1,265 | 215 |
| Total | 400/400 | 400,419 | 1,337,100 | 287,295 | 5,618 | 557 |

97,788 semantic command bytes matched. The 3,300 bytes after the
packet return word are deliberately neither generated nor compared.
No full guest-memory or LS/channel-state equality is claimed.

The fresh Clang -O2 ASan/UBSan run used the exact committed new
headers, C driver and Python runner, the unchanged previous native
vertex/packet models, and a local extraction of the repository's
scalar reference arithmetic (not the full production helper header).
No sanitizer findings were reported. The four changed source blob
hashes were verified against GitHub.

Local negative checks rejected wrong fingerprint, wrong size,
non-affine palette, changed GET address/tag, corrupted vertex/index/
packet PUT bytes, truncated fixture and trailing byte. A substituted
diagnostic ID produced an identical replay fixture. This substitution
is a synthetic alias test, not a Release gameplay result.

## Reproduce

    python tests/run_xrd_live_combined_replay.py CAPTURE_DIRECTORY --sanitize

The runner can select one canonical workload with --image or accept
a prebuilt driver via --exe. The older isolated suffix runner still
uses the historical double-precision hypothesis and is expected to
report its ten mismatches; it is not the combined replay.

## Remaining work

Reconstruct RSX post-return padding or prove that the extra bytes can
be safely preserved/ignored under the actual command publication
contract. Then recover and verify staged LS/channel and job lifecycle
effects, high-address output mapping and MFC ownership before live
dispatch. Test the full production helper implementations and Windows
runtime. No Release captures were supplied, so its actual workload
identity, acceptance and performance remain unverified.

Existing production dispatch and default-off gating are unchanged.
No FPS gain, runtime equivalence, or new live enablement is claimed.


## Batch 15: complete DMA payload and local-store address replay

Recovered the original three-slot, 8192-byte-per-slot output ring from
the staged Context2 output/scratch pointers. The vertex phase cycles
through the slots using its input/output chunk sizes (8160/8160,
7840/7840, or 7840/5600 bytes). Index GETs start 32 bytes into their
slot; filtered index PUTs begin at the destination's low four address
bits, whereas unfiltered PUTs retain the 32-byte offset. The command
packets occupy separate 2048-byte regions starting at offset 32 of
the next packet slot, selected from the index lookahead count.

The combined replay now initializes the ring from the immutable staged
LS snapshot, overlays captured GET payloads at **predicted** offsets,
and overlays native-generated PUT bytes. Packet construction overwrites
the semantic words through the return command and preserves the
remaining bytes in the rounded DMA span. The observed LSAs and all
recorded PUT bytes are used only as comparison oracles, not to select
ring offsets or provide padding. No full final LS image is reconstructed.

Fresh ASan/UBSan combined replay of all 400 selected captures:

| Image | Matches | Ordered DMA records | Command padding bytes matched |
|---|---:|---:|---:|
| 20482 | 100/100 | 769 | 940 |
| 20483 | 100/100 | 1,463 | 712 |
| 20484 | 100/100 | 2,121 | 476 |
| 20489 | 100/100 | 1,265 | 1,172 |
| Total | 400/400 | 5,618 | 3,300 |

All 10,657,586 PUT bytes matched, including 97,788 semantic packet
bytes and the previously unmodeled 3,300 padding bytes. All transfer
commands, EA, LSA, sizes and tags matched. The 14,547,280 captured
GET bytes remain replay inputs. No sanitizer findings were reported.
Nine local negative checks rejected changed vertex GET LSA, packet
LSA, padding oracle, initial staged padding, ring base, semantic
packet word, GET tag, truncated fixture, and trailing data.
The exact four changed code blobs were checked against GitHub.
The local test build still uses extracted scalar reference helpers;
a full production-header/SIMD build is not established.

The reproduction command remains:

    python tests/run_xrd_live_combined_replay.py CAPTURE_DIRECTORY --sanitize

Prebuilt drivers from Batch 14 must be rebuilt: the private replay
fixture now includes the staged ring and expected LSA per transfer.

The remaining boundary is live integration, not command padding:
recover high-address guest memory mapping and publication/ownership
contracts, verify channel and completion effects, bound live inputs
and aliases before starting native execution, and test the actual
Windows build. Captured GETs are supplied by the offline oracle, not
by a live MFC engine. No production dispatch was added, and no
Release compatibility or FPS claim is made.


## Batch 16: staged runtime adapter and guarded graphics transport

The shared staged workload core now has a side-effect-free preparation
phase and an execution phase that takes a synchronous DMA callback and
caller-owned local store / temporary buffers. Offline combined replay
uses the same preparation and execution code as the new runtime path,
rather than a separate replay implementation. The private replay fixture
now carries the original complete staged LS and descriptor; rebuild any
previous prebuilt replay executable.

Preparation verifies the captured Context2 layout, 144-byte IO block,
24576-byte output ring, variable scratch size (16 bytes per vertex plus
64), 24576-byte stack, cache geometry, variable affine palette, descriptor
reserved fields, formats and modes. Bounds are deliberately restricted to
8192 vertices and 32766 indices. All possible output spans are checked
before starting DMA, including the full padded lookahead reads, the
maximum possible rounded command packets, and overlaps with inputs,
other outputs, image, descriptor and staged metadata. An unused command
pointer is ignored if its corresponding pass is disabled (observed in
16 of the supplied captures).

The new runtime transport preserves the original raw image SHA-256
registry. Only images 20483, 20484 and 20489 have independently verified
raw identity entries; 20482 remains offline-only until its raw image
SHA-256 is available. A staged-image digest cannot substitute for the
original image digest because staging overlays kernel-context bytes.

The transport requires a private MFC engine, no outstanding queue/list
or reservation state, no enabled interrupt/event mask, committed
readable/writable pages, and no relevant diagnostics. High main-memory
ranges must be in tracked LV2 allocations (0x31000000..0x3fffffff);
RSX local writes must be in the actual GCM-registered local aperture
and retain the normal PUT hook. The existing ordinary-RAM native gate is
unchanged. No new demand-commit or direct guest PUT path is introduced.
The original MFC submit path handles 2/4/8-byte tails and publication.
The captured tag queries are immediate/all-mask; the adapter checks
synchronous completion and restores final tag latches through the
existing channel implementation, rather than recreating each query
instruction. Existing halt/teardown handles successful completion or
terminal failure. Decline before DMA falls back; execution failure never
replays the job.

The extra read-only index/bone-index preflight assumes that the queue's
payloads are stable for the duration of the synchronous job. Allocation
membership and committed-page checks do not pin allocations or prove
cross-worker lifetime, and this assumption still needs real-runtime
verification. The extra scan and address queries also have a performance
cost. Full LS/register/channel-history equivalence is not claimed.

### Validation

Fresh local Clang -O2 ASan/UBSan with extracted scalar reference helpers:
all 400 captures matched through the new shared core and staged decoder,
including 5,618 ordered DMA records and all 10,657,586 PUT bytes. Thirteen
local negative cases were rejected (bad image size, scratch geometry,
selector, reserved descriptor word, non-affine palette, input/output
overlap, protected descriptor overlap, count limit, mode, overflowing
output, missing required packet destination, changed DMA tag, truncated
fixture). Eleven failed in preflight and two during mock transport.
The exact new core/decoder/driver/runner blobs were checked against the
local test files. This is a synchronous mock-MFC test, not an execution
of the new real runtime adapter or a Windows/production SIMD build.

### Experimental build configuration (not yet runtime-validated)

Both build options are OFF by default:

    -DPS3RECOMP_XRD_NATIVE_JOBS=ON
    -DPS3RECOMP_XRD_LIVE_JOBS=ON

The new path additionally requires the existing master
`SPU_NATIVE_XRD_EXPERIMENTAL=1`, explicit
`SPU_NATIVE_XRD_LIVE=1`, the relevant per-image enable/profile, and a
private MFC engine (`SPU_MFC_PRIVATE_ENGINE=1`). Capture and diagnostics
continue to select lifted execution. Do not enable these settings for
normal gameplay before a successful actual runtime build and controlled
acceptance test. Start by compiling with the flags and executing with
the live gate disabled; then validate one enabled image at a time
against the lifted baseline, including counts, completion, RSX output
and audio/video correctness. A decline can be expected if the live
allocation is not in the tracked range or pages are uncommitted.

No full current-runtime build was possible here (GitHub clone DNS
failure). No actual high-address allocation membership/ownership,
real MFC execution, Windows integration, Release gameplay or FPS
improvement has been verified. Keep the PR draft and all new gates
disabled by default.
