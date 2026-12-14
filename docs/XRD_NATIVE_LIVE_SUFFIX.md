# XRD664 live-capture index and RSX packet recovery (2026-12-14)

## Implementations

Batch 13 extends the separate offline workload models in Batch 12. No game
data or generated lift is included. The staged runtime and enablement
remain unchanged.

- Index phase: read 16-bit big-endian triangle lists, with 1360 triangles
  (8160 bytes) per chunk and the captured ordered lookahead GET. Compact
  retained triangles in order and publish contiguous output with 2/4/8-byte
  alignment head, aligned bulk, and 8/4/2-byte tail.
- Triangle classification: transform the captured completed vertex positions
  by the first 64 bytes of cache buffer 0; reject triangles sharing a
  clip-plane outcode and retain positive homogeneous XYW determinants.
  The flag in parameter word 0x68 selects filtering versus straight copy.
  This is a host-double hypothesis, not recovered SPU arithmetic. Using
  abs(W) instead of signed W resolves all 12 mixed-W 20484 mismatches.
  max(W,0) is also consistent with these cases; exact plane rules remain
  unresolved. Subtracting the first point before evaluating the determinant
  eliminates four numerical cancellation mismatches in 20483.
- Command packets: construct semantic RSX vertex-array format/offset
  methods, optional attributes and passes, index buffer binding, aligned
  initial draw range, grouped ranges of up to 256 indices, state cleanup,
  and final return word. The packet size is rounded to 16 bytes in the
  recorded DMA; bytes after the return word are deliberately not generated.

## Captured differential tests

Ran the new standalone C implementations on the same 400 clean gameplay
captures with Clang -O2, -ffp-contract=off and ASan/UBSan. No original lift
archive, extracted helper header, full runtime build, or VM was needed for
this stage-isolated test.

| Image | Input indices | Index DMA records | Index cases matched | DMA records in matched cases | Semantic packets matched |
|---|---:|---:|---:|---:|---:|
| 20482 | 81,873 | 277 | 94/100 | 242 | 142/142 |
| 20483 | 513,090 | 503 | 100/100 | 503 | 100/100 |
| 20484 | 522,567 | 473 | 100/100 | 473 | 100/100 |
| 20489 | 219,570 | 402 | 96/100 | 391 | 215/215 |
| Total | 1,337,100 | 1,655 | 390/400 | 1,609 | 557/557 |

All semantic packet words (97,788 bytes) and rounded DMA sizes matched
independently using the reference kept-index counts. The 3,300 bytes of
post-return padding are not compared. Some differ from initial LS contents,
so padding cannot be reconstructed by simply copying the staged LS.

The index replay uses recorded vertex PUTs as its input; packet replay uses
the recorded filtered index count, not the candidate's count. This is
intentional stage isolation, not a full-job differential result.

All four new code files were verified against exact committed Git blob hashes.
Six local negative checks rejected an altered GET address, out-of-range
vertex index, corrupted index PUT, changed packet word, truncated packet and
trailing data. No sanitizer finding was reported in these runs.

## Reproduce

    python tests/run_xrd_live_suffix_replay.py CAPTURE_DIRECTORY --sanitize

The runner deliberately returns nonzero while any index or packet comparison
fails. Ten current arithmetic mismatches are preserved in its output.
No capture payload or generated lift is required in the repository itself.

## Remaining implementation boundaries

- Resolve six 20482 and four 20489 captures. The double hypothesis
  misclassifies nearly degenerate or coincident projected triangles.
  Recover the original instruction ordering, SPU truncation, and clip
  rules from the staged images; do not fit tolerances to these captures.
- Reconstruct exact post-return padding writes, or prove the padding is
  architecturally irrelevant under the actual publication contract.
- Integrate the verified vertex, index and packet phases into a single
  replay with no recorded intermediate results supplied to the model.
- Resolve high-address guest output mapping, lifecycle and MFC ownership
  before considering live dispatch. Retain lifted default and draft PR.
No performance or FPS claim is made.
