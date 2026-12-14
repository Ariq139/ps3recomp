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
