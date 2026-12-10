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
    $env:SPU_NATIVE_CAPTURE_IMAGES = "20489,20483,20484,103"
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
