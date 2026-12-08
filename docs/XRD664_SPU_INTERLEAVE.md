# Guarded invariant SHUFB interleaving: image A96F7BFCEB376D57

Stacked on PR #58. Generated game source and default settings are unchanged.
No LS access is eliminated, no DMA scheduling or FP operation is changed.

| Region | Low control r103 | High control r104 | Other SHUFB |
|---|---:|---:|---:|
| [0x654,0x1324), entry 0x658 | 68 | 64 | 68 |
| [0x2DFC,0x3AD0), entry 0x2E00 | 68 | 64 | 68 |

The original lifted source has zero writes to either control in either
region. The original image bytes at LS 0x6590 and 0x65A0 are respectively
00 01 02 03 10 11 12 13 04 05 06 07 14 15 16 17 and
08 09 0a 0b 18 19 1a 1b 0c 0d 0e 0f 1c 1d 1e 1f.
These are the low and high two-source 32-bit word interleaves.

The opt-in transform runs the existing pure-block/GPR validator first.
It rejects any whole-register or lane write to either selected control,
clones the validated promoted body, rewrites only canonical SHUFB calls
using those exact controls, and renames internal labels. Full live GPR
values are compared once before the clone. Mismatch uses ordinary
promotion, and original guard failures use the reference helper.
FMA pairing is a separate experiment. SSE4.1/AVX2 uses unpack operations;
the portable implementation copies exact word lanes.

## Verified build and replay

Add "interleave_shufb": [103, 104] to each NATIVE entry in the local
source-pinned manifest from PR #58. Omit it for ordinary promotion.
The CLI equivalent is --interleave-shufb 103 104, which requires
--require-verified and real captures; at least one must contain matching
entry GPR values. Nonmatching captures are replayed as well.
Replay checks native guard eligibility and mask classification, all GPRs
and LS bytes. The sidecar records register indices, static replacement
counts and matching capture SHA256 values. For direct replay of a normal
nonprofiled candidate use --leaf-block --transformed
--interleave-shufb 103 104 plus the effective build flags.

P5_SPU_OUTLINE_PROFILE=ON is diagnostic only: specialized and
specialized_iter report how often the clone actually ran. Native count
alone is not evidence of specialization. Build without profile for timing.

Run tools/test_spu_interleave_outline.py --compiler clang, optionally
--avx2 on compatible hardware. It checks actual lifted static counts,
all 256 single-bit mask mutations, random and identical-source operand
parity, mutable-control and tampered-transform rejection, synthetic
full GPR/LS equality, diagnostic/IRQ/ownership fallbacks, normal and
profiled copies, and scalar-helper builds. Run the existing fixtures too.

## Benchmark

Compare ordinary promoted vs specialized both-loop builds with identical
capture corpus, compiler, ISA, scene and settings. If needed enable each
loop separately. Keep PR #58's four-way baseline experiment separate.
Measure activation, iteration coverage and paired replay ns/call on
distinct inputs. Compare text size, instruction-cache/spill behavior if
available, image 20489 execution time/job, frame times, audio gaps and
rendered output. The clone increases code size; static replacement count
does not establish speedup. Reject any mismatch or regression.

The Windows runtime captures and generated candidates were inaccessible
in the review environment. No real replay, full build or gameplay FPS
result is claimed. Keep the experiment off by default and draft until
verified locally.
