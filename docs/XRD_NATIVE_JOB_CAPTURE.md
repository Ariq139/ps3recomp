# XRD native SPU workload capture (SPURCAP1)

The December 1 battle trace supplies cost and image priorities, but not the
guest bytes required to validate the native workload replacements. The
capture facility is a separate opt-in diagnostic build on the PR #64 branch.
It does not activate any native replacement.

## Collect one real combat capture

Use the usual game-build configuration, on this branch, adding:

    -DPS3RECOMP_SPU_NATIVE_CAPTURE=ON

Reconfigure and rebuild the actual title executable (including its runtime
library); a new environment variable cannot instrument an old executable.
The option defaults OFF, independently of PS3RECOMP_XRD_OPTIMIZE.
No capture hooks or TLS checks are emitted by the new capture interface when
this build option is OFF. Existing optimization flags can remain as they were.

In PowerShell, from the directory used to launch the title:

    $cap = Join-Path $PWD "spu_replay"
    New-Item -ItemType Directory -Force $cap | Out-Null
    $env:SPU_NATIVE_CAPTURE = "1"
    $env:SPU_NATIVE_CAPTURE_IMAGES = "20489,20483,20484,103,152"
    $env:SPU_NATIVE_CAPTURE_LIMIT = "100"
    $env:SPU_NATIVE_CAPTURE_STRIDE = "32"
    $env:SPU_NATIVE_CAPTURE_MAX_BYTES = "2097152"
    $env:SPU_NATIVE_CAPTURE_TOTAL_MB = "512"
    $env:SPU_NATIVE_CAPTURE_DIR = $cap
    $env:SPU_NATIVE_CAPTURE_ARM_FILE = Join-Path $cap "arm"
    Remove-Item $env:SPU_NATIVE_CAPTURE_ARM_FILE -ErrorAction SilentlyContinue
    Write-Host "Arm file:" $env:SPU_NATIVE_CAPTURE_ARM_FILE

Launch the rebuilt title from this same shell using the normal command.
When combat is active, create the printed arm file in another shell:

    New-Item -ItemType File -Force "FULL_PATH_TO_spu_replay\arm" | Out-Null

The recorder checks for the arm file periodically during selected jobs.
Once armed, it stays armed until the process exits. Without an arm-file
setting, recording starts immediately. A new run-* directory is created
for each process; no previous capture is overwritten.

Play through several seconds of combat. Wait until enough .spcap files
appear, then exit normally. If an image is infrequent, reduce STRIDE to 1
in a separate capture run. IDs are decimal and may depend on the title's
registration order; each file also records the actual image fingerprint.

Summarize the new capture directory:

    python tools/xrd_native_capture_report.py "FULL_PATH_TO_run-directory"

Zip the selected run-* directory and include the report, executable build
commit, CPU model, compiler, CMake flags and environment optimization flags.
For Windows PowerShell, Compress-Archive -Path <run-directory> -DestinationPath
<archive.zip> is sufficient. Do not upload unrelated guest memory dumps.
Capture files contain game data in raw local store and DMA buffers.

## Limits and evidence

| Variable | Default | Accepted |
|---|---|---|
| SPU_NATIVE_CAPTURE | off | exact 1 to enable |
| SPU_NATIVE_CAPTURE_IMAGES | 20489,20483 | up to 8 distinct decimal image IDs |
| SPU_NATIVE_CAPTURE_LIMIT | 100 | 1..500 attempts per image |
| SPU_NATIVE_CAPTURE_STRIDE | 32 | 1..1000000, every N selected jobs after arming |
| SPU_NATIVE_CAPTURE_MAX_BYTES | 2097152 | 524288..8388608 bytes per job |
| SPU_NATIVE_CAPTURE_TOTAL_MB | 512 | 8..2048 MiB total (including in-flight reservations) |
| SPU_NATIVE_CAPTURE_DIR | spu_replay | existing parent or creatable directory |
| SPU_NATIVE_CAPTURE_ARM_FILE | unset | optional path created during gameplay |

At most one active capture per worker thread, with an immutable image and
descriptor snapshot and private local store. The actual staged LS image
and GPRs are copied after ordinary runtime preparation, before entry.
This preserves descriptor, IO, cache, Context2 and binary-overlay bytes
as observed by the lift. The raw image fingerprint is computed on the
immutable image before staging modifications. Channel writes, returned
channel reads/counts, and ordinary GET/PUT payloads are recorded in order.
Normal and fast ordinary DMA copies are instrumented at the copy sites.
Payloads are taken from LS at transfer time, not by rereading potentially
changed guest memory. No extra guest-memory reads are added for capture.

Each file includes begin/end sequence numbers among captured jobs, exit
PC, status, stop code, manager completion verdict and mailbox state. These
are *not* queue-retirement order or a full global memory interleaving.
Use the existing queue ftrace separately for actual scheduling evidence.
The capture does not snapshot all guest memory or prove concurrent memory
ownership. It does not capture failed/hung jobs that never return.
Nonordinary MFC commands (lists/atomics/barriers etc.), missing payloads,
transfer operand mismatch, nested work, outstanding reservation/stall,
and truncation are marked diagnostic-only. Coalesced list payloads and
atomic effects are not reconstructed. PC values are the runtime's PC
checkpoints, not necessarily the exact guest instruction PC.

The file is written after the lift returns, via a temporary file and
rename. Invalid configuration or I/O failures do not alter job results.
Attempts can be consumed without a file when memory or budget is unavailable.
Capture perturbs scheduling and costs time/memory/disk; do not use capture
runs to claim FPS or CPU improvements. Keep the existing lifted path for
all capture runs. Use a noncapture build for performance measurements.

## Binary format (version 1)

All integers are little-endian u32; raw LS and DMA payload bytes retain
their original byte order. The first 160 bytes are the eight-byte magic
SPURCAP1 followed by 38 words, as named by FIELDS in the report reader.
Then 512 GPR words (register-major, four words each), then 262144 LS
bytes. The descriptor and context offsets in the header point into that
LS snapshot. Each following event has ten u32 fields:

    kind, pc, code, value, lsa, ea_lo, ea_hi, size, tag, payload_length

Kinds 1/2/3 are channel write/read/count; code is the channel number,
value is the returned or written preferred word. A write to MFC_Cmd also
includes the requested DMA operands. Kind 4 is an actual transfer; code is
the MFC command, value zero; payload_length bytes immediately follow the
record. Other events have no payload. Flags: 1 truncated, 2 nonplain
command, 4 missing transfer, 8 operand mismatch, 16 nested job,
32 outstanding command/stall/reservation.

## Standalone verification

    python tests/run_spu_job_capture.py

On Linux with Clang, this builds the capture writer and test harness under
ASan/UBSan and runs the strict Python reader over emitted files. An optional
first argument selects a different header-source root for historical
reproduction. Tests exercise exact GET/PUT payload preservation, flags for
missing/mismatched/nonplain/truncated transfers, eight concurrent workers,
per-image quotas, stride, arm file, invalid configuration, disabled mode,
total budget, corrupt framing and no writer symbols in the disabled object.

The tests passed locally using the November archived baseline-source
headers, as used in the prior workload replay tests. Full current-runtime
and Windows builds have not yet run (remote clone DNS is blocked in this
environment); the current branch hook edits were checked against the
connected repository source. This is a capture diagnostic, not a validated
native replacement or a measured gameplay speedup.

## Offline differential replay of captured jobs

On AVX2-capable Linux with Clang and Python 3.9+, extract the original
user-supplied image/lift archive, and run from the PR #64 checkout:

    python tests/run_xrd_capture_replay.py /path/to/extracted/archive /path/to/spu_replay/run-directory

The runner checks the archive SHA-256 manifest (including the exact raw
binaries and lift sources/headers used), builds the five unmodified lifts
and the independent native models once, then checks each local .spcap in
a separate process with a 15-second replay limit. Use only trusted local
captures and archives; this is not a sandbox for arbitrary guest code.

The reference runner restores the recorded initial register words and LS
bytes, verifies the fingerprint, image size, and staged image bytes
(except the documented kernel-context overlays), then replays the
captured channel sequence. GET and channel-read values are supplied
by the recording; PUT bytes and requested DMA/channel operands must
match, in order. The replay requires the supported manager-return
sentinel and matching status/stop state. It implements only the ordinary
MFC and decrementer/tag channels needed by the recovered paths.
It does not reproduce arbitrary scheduler or channel behavior.

The native model prepares its plan using the captured descriptor and
staged IO/cache snapshots at the Context2 pointers, using the Context2
selector rather than the host-worker index. GET callbacks supply recorded
payloads in order; PUT callbacks check their bytes, EAs, lengths and
tags without modifying a live guest arena. The range predicate checks
32-bit span geometry, not real VM ownership or commitment. No reference
or native invocation touches live title memory.

Per-file outcomes:

- matched: the supported lifted reference and native workload agree with
  the captured transcript and all ordinary PUT payloads.
- native-declined: the reference matches, but the strict native ABI,
  descriptor or format gate rejects the capture.
- unsupported: e.g. another fingerprint, flagged capture, unsupported
  completion, or staged binary mismatch.
- mismatch: the reference or native replay does not match the recording.
- malformed, crash, timeout: no correctness conclusion.

A matched result is conditional on the captured reads and the selected
helper/compiler semantics. It is not independent validation of
decrementer timing, global memory interleaving, coherence, queue retirement,
or frame performance. Different generated lift/runtime versions can
produce replay mismatches; provide the exact title build information.
The runner supports the three recovered vertex modes, the narrow 103/152
flag-publication mode, and the 20493 single-transform mode. Native-declined
and unsupported records are not counted as successful replacements.

### Synthetic capture round-trip regression

    python tests/run_xrd_capture_replay.py /path/to/extracted/archive --self-test --sanitize

An optional --headers /path/to/header-source-root selects a specific
runtime/header baseline. Locally, Clang 17 AVX2 -O1 -ffp-contract=off
with the archived November baseline headers was used. ASan/UBSan
instrumented the new fixture/capture writer and replay/native code,
not the unchanged original lifted objects.

Results:
- All 95 archive checksums verified.
- The synthetic differential fixture ran 2048 cases per image, covering
  2,076,780 vertices. Its optional recorder emitted the first 32 cases
  per image, including tails, slots, chunk boundaries and in-place output.
- All 64 synthetic .spcap files matched both the lifted reference
  (channel sequence and PUT bytes) and native models (ordered transfers
  and PUT bytes).
- Six negative cases classified correctly: corrupt PUT, altered channel
  write, flagged/truncated recording, incompatible ABI tag (reference
  passes but native declines), staged image corruption, and malformed
  file length.
- The existing noncapture differential script passed again with all
  4096 cases. The additional header copy keeps its historical-header
  build supported.

Exact tested blob IDs:
  tests/replay_xrd_capture.c 0f9d3b9a0c35243b9506905873fb99f27ea94ec6
  tests/run_xrd_capture_replay.py ec6154d09430653d5be70c699ba0c2b629d544e7
  tests/test_xrd_native_jobs.c c3f3377092e475d87e8cb19234f638df3b3c6518
  tests/run_xrd_native_jobs.sh bae199785cf823e38de1600fcd38a7d2f5b53fc4

No genuine title .spcap files have been supplied yet. Full current-runtime
Windows integration remains unverified (GitHub clone DNS failure persists).
No live-job activation or new performance claim follows from this test.

### Batch 6 update

Image 20484 (3459B0866D6A73E2) now has a rigid 28-byte native model and
is included in both replay scripts and the capture report. The updated
self-test passed all 96 synthetic capture round trips and six negative
cases, using already compiled unmodified lift objects after the fresh
three-image build exceeded the tool execution limit. The original capture
configuration remains unchanged; it already selects 20489, 20483, 20484
and 103. No live title capture or production activation has been verified.

### Batch 7 update

The deferred graphics worker fingerprint 11C79FF8C1948A26 is registered
as image 103 in the archive and as image 152 in Release. The capture
filter includes both IDs; offline identity is still fingerprint and
byte size. The replay runner now supports the original graphics lift
and a strictly restricted flag-publication mode. A successful reference
replay outside that mode returns native-declined; unsupported channel
paths may fail reference replay. The 128 synthetic round trips, one
release-ID alias check and seven negative cases passed using the
archived baseline headers and previously compiled unmodified lifts.
The complete graphics algorithm is not replaced. Actual gameplay
103/152 recordings remain necessary to identify the expensive modes.

### Batch 8: shared transform candidate and video collection scope

For a separate recording targeting the newly recovered 20493 transform
mode, use the existing capture build and change only the ID filter:

    $env:SPU_NATIVE_CAPTURE_IMAGES = "20493,24594"

24594 is the candidate Release prescan region ID, not a confirmed runtime
job ID or submitted fingerprint. The matching padded-region SHA-256 is
documented in the reverse-engineering report. If the Release title
registers a different ID, use that ID instead and verify the recorded
fingerprint and size. The general SPURCAP1 offline replay executable now supports the exact
18,320-byte B60721C9C1AA64F2 image for the single-transform mode.

The shared embedded Sofdec2 video-decoder image 1 is a persistent
SPU thread, not a SPURS JQ job. The current capture build does not
capture that thread by adding 1 to the job filter. For movie playback,
collect an ordinary title profile separately; a dedicated thread
protocol recorder is still required before full decoder replacement.

### Batch 9: B607 capture replay

To build only the 20493 reference and replay executable, use:

    python tests/run_xrd_capture_replay.py EXTRACTED_ARCHIVE CAPTURE_DIRECTORY --only-20493

Targeted self-test:

    python tests/run_xrd_capture_replay.py EXTRACTED_ARCHIVE --only-20493 --self-test --sanitize

The default runner now builds all five supported fingerprints. For B607,
reference replay verifies all channel requests and PUT bytes. Native
replay verifies the five ordinary transfers (GET tags 3,4; PUT tags
6,6,0), with the original snapshot guard. Nonzero metadata is still
conservatively rejected before any native publication, even if the
reference reproduces the recording. This is an offline decline, not a
live fallback authorization.

The targeted self-test passed a fresh compilation with archived November
baseline-source headers: 95 archive checksums, 2048 differential cases,
32 captures produced by the existing capture writer, seven negative
classifications and a synthetic ID 24594 alias check. The alias test
only changes the diagnostic ID; it does not establish a live Release
submission identity. No five-image aggregate build was run in this
batch. The next profiling target 20482 can be added to a separate
capture run; do not infer its input format from the vertex models.

### Batch 10: C281 reference-only replay (20482)

Use a separate capture run with the existing recorder:

    $env:SPU_NATIVE_CAPTURE_IMAGES = "20482"

Collect at least 100 completed jobs from gameplay if possible, and retain
both the capture files and associated profile. The fingerprint must be
C2810FE1F32B0D47 (25,696 bytes). To check the captures against the original
lift without enabling any candidate native implementation:

    python tests/run_xrd_c281_probe.py EXTRACTED_ARCHIVE CAPTURE_DIRECTORY --headers HEADER_SOURCE_ROOT

The synthetic self-test is:

    python tests/run_xrd_c281_probe.py EXTRACTED_ARCHIVE --self-test --headers HEADER_SOURCE_ROOT

The runner classifies matching reference transcripts as reference-matched;
this is not native equivalence. In the fresh synthetic regression, all
32 reference captures and five negative cases passed. The independent-record
two-matrix arithmetic hypothesis failed 2037 of 2048 whole-arena comparisons,
although its 6110 DMA records matched. It remains a test-only negative
control. Actual title captures are required to identify the record and
rolling-buffer contract. There is no C281 production registry entry.
