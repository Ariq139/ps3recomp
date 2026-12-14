# XRD664 live-capture vertex workload recovery (2026-12-14)

## Scope

The supplied battle capture contains 600 SPURCAP1 jobs, of which 592 are clean
completed captures. The eight truncated records belong to image 103. This batch
implements only the vertex-processing prefix of four image families; it does
not implement the later index filtering or publication work. No capture,
raw guest binary, or generated lift is committed.

The capture build used the previous PR head af8c14f9, with native replacement
disabled and a temporary compatibility overlay. The two overlay build fixes
are now on the branch (c5c9265e and 58724407). The updated branch itself has
not been built on Windows.

## Implemented

The observed input descriptor contains a 144-byte parameter block. The
vertex source, destination, count and format are at offsets 0x40, 0x44,
0x5c and 0x64, respectively. The first secondary-index GET is distinct
from the vertex DMA prefix in all 400 selected captures.

| Image | Input/output bytes per vertex | Vertices per chunk | Captures | Vertices | Prefix transfers | Unmodeled suffix transfers |
|---|---:|---:|---:|---:|---:|---:|
| 20482 | 20/20 | 408 | 100 | 26,367 | 350 | 419 |
| 20483 | 24/24 | 340 | 100 | 123,820 | 860 | 603 |
| 20484 | 28/28 | 280 | 100 | 184,781 | 1,548 | 573 |
| 20489 | 28/20 | 280 | 100 | 65,451 | 648 | 617 |
| Total | | | 400 | 400,419 | 3,406 | 2,212 |

The rigid 20-byte kernel transforms position and one packed direction,
preserving the last word. The weighted 28-to-20 kernel reuses the existing
four-influence transform and drops the two weight/index words. Actual
palette sizes range from 8 to 216 matrices. The native phase accepts
counts through 65,536 as an explicit engineering bound, not a claim of
observed coverage; the captured maximum is 5,500. The ordered lookahead
GET and aligned 16/8/4-byte PUT tails match the captured vertex prefix.
The existing synthetic full-job implementations and runtime dispatch
remain unchanged.

## Replay

From a checkout of the branch, run:

    python tests/run_xrd_live_vertex_replay.py CAPTURE_DIRECTORY --schedule-only
    python tests/run_xrd_live_vertex_replay.py CAPTURE_DIRECTORY --sanitize

The first command validates ordered address, length, command and tag
geometry. The second compiles the native phase and compares every vertex
PUT byte against the recorded lift output; it feeds recorded GET payloads
and the staged matrix/palette, not a live VM. The output explicitly counts
the unmodeled suffix. The original lift archive is not needed for this
prefix comparison. The staged LS SHA-256 values reported by the runner
are not raw executable identity checks.

## Validation performed here

All 400 prefix schedules matched. All 400 C prefix replays matched
byte-for-byte under ASan/UBSan using the exact committed new header and
driver, exact copied existing vertex/job headers (Git blob hashes matched),
and a local extraction of the current repository's scalar reference
arithmetic helpers. The full production helper header and SIMD fast
path were not built because the checkout cannot be cloned in this
environment (DNS failure). The Python runner and report reader matched
the committed Git blob hashes. An independent NumPy prototype matched
399/400 cases; its two differing position words in image 20482 matched
when using the exact integer scalar reference arithmetic in C.

Five driver negative checks passed: altered DMA address, corrupted PUT
byte, out-of-range bone index, truncated fixture, trailing bytes.
No full-job equality, live runtime compatibility, ownership, timing,
or FPS claim follows from these results.

## Next implementation boundary

The remaining 2,212 transfers belong to index processing and final
publication. Recover those algorithms and verify their ordered transfer
payloads before constructing a full job replacement. Actual gameplay
destinations include addresses in the 0xC0000000 region; the current
runtime ordinary-RAM gate rejects those. Preserve the gate until the
mapping and MFC publication contract is established. Images 103 and
20493 remain separate workstreams. Keep PR draft and do not enable these
partial vertex phases in production.
