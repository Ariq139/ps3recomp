# XRD664 image 20489: verified geometry-loop experiment

Image fingerprint: A96F7BFCEB376D57; registered image 20489 in the reported run.
The two selected regions are in p5_job_A96F7BFC_spu_func_00000040:
[0x654,0x1324), entry 0x658, and [0x2DFC,0x3AD0), entry 0x2E00.
The user reported one 528,528-byte capture per loop, with exact reference and
promoted replay under Clang -mavx2 -mfma. Those local captures and generated
candidate files are **not** part of this PR; the result was not reproduced here.

## Scope and guard

Keep original guest instruction order, local-store helpers, all GPR commits,
and original continuation. The outlined caller requires the runtime's private
host-job LS predicate and interrupts disabled. Otherwise it calls the reference
helper. The existing register-promotion guard still rejects diagnostics,
uninitialized diagnostic gates and context aliases. No guard is relaxed and
no native loop becomes the default. Do not force diagnostic globals to zero
to obtain a faster result. Guard initialization can differ when LS probes
are compiled out; use the counters to detect this rather than guessing.

A capture stores all 128 GPRs, 256 KiB LS and selected context/FP fields before
and after one invocation. It does not model live DMA/channel/interrupt engines,
external observers, every branch outcome, or the full floating-point environment.
It proves agreement for the captured state, not all possible states.

## Verified build chain

Set P5_SPU_GEOMETRY_LOOP_MODE=OFF, P5_SPU_MAIN40_LOOP_MODE=OFF,
P5_SPU_MAIN40_LOOP2_MODE=OFF, and P5_SPU_NATIVE_CULL=OFF for **all four**
controlled builds below. This last setting is needed because the manifest
starts from the original TU, not the already-promoted culling copy. It is a
controlled experimental choice, not a new default. Use a fixed ISA
(P5_SPU_SIMD=AVX2 on a compatible host), not AUTO.

Create manifests on the local machine from the original source SHA256
(e.g. PowerShell Get-FileHash -Algorithm SHA256). Use the original source
relative to the title SPU directory. The following is a template; replace
the hash and compiler with actual local values, and use absolute forward-slash
capture paths or paths relative to the manifest.

    [
      {
        "source": "spu_job_A96F7BFCEB376D57/spu_recomp.c",
        "sha256": "<actual original source sha256>",
        "function": "p5_job_A96F7BFC_spu_func_00000040",
        "start": "0x654", "entry": "0x658", "exit": "0x1324",
        "image": 20489, "mode": "NATIVE",
        "compiler": "clang",
        "captures": ["loop1-pc0658.bin"]
      },
      {
        "source": "spu_job_A96F7BFCEB376D57/spu_recomp.c",
        "sha256": "<same original source sha256>",
        "function": "p5_job_A96F7BFC_spu_func_00000040",
        "start": "0x2DFC", "entry": "0x2E00", "exit": "0x3AD0",
        "image": 20489, "mode": "NATIVE",
        "compiler": "clang",
        "captures": ["loop2-pc2E00.bin"]
      }
    ]

Pass -DP5_SPU_VERIFIED_LOOP_MANIFEST=<manifest.json> to CMake. Entries for
one source are chained in manifest order, with nonoverlapping intervals.
Each child verifies the preceding output hash and original source identity.
Each NATIVE step reruns reference and native replay before publishing its
normal output; inspect the .outline.json files for source, output and capture
hashes, compiler and flags. The manifest uses the existing fixed-ISA replay
flags (including -ffp-contract=off and the selected truncation setting), not
necessarily the user's earlier -mfma flags. Record the actual compile commands
and compare with replay flags; separately verify any different build flags
and compiler/ISA configurations before making a production claim. Do not
substitute independently generated full TUs for the chained output.

## Diagnostic-only activation measurement

Use -DP5_SPU_OUTLINE_PROFILE=ON in separate verification builds. This emits
a diagnostic copy after normal helper replay: increments a local iteration
counter at the actual entry label, reports whether promoted or reference code
ran, and records elapsed time and fallback reason. Counters are per generated
loop site, serialized only after the call; image/entry are included in each
line. First completion and every 256th completion print cumulative
[SPU-OUTLINE] totals. Last partial interval is not emitted; use deltas between
complete lines, not the final partial sample. Timings exclude the stats lock
and output but include profiling and guard overhead. A zero native count
means the experiment did not exercise the native path. A nonzero
uninitialized count points at an initialization/eligibility issue, not proof
that the guard is wrong. Do not use profile builds for primary FPS results.

For both loops collect diverse real captures (target 30-100 per loop, but
coverage matters more than count): short/long trips, every internal branch
outcome, different alignments and strides, overlapping LS regions, extreme
FP inputs, scene transitions, workers and fallback conditions. Capture one
invocation per process with the existing SPU_KERNEL_CAPTURE_SCOPE=outlined
selector and vary the scene before arming or selecting the desired input.
Use the captured state replay and paired --benchmark-iterations feature with
--leaf-block --transformed and the exact helper/flags; use normal, not
profile-instrumented, sources. Replay alone cannot validate external state.
Do not claim coverage of a branch without measuring it.

## Controlled gameplay benchmark

| Build | Manifest | Geometry |
|---|---|---|
| A | none | original |
| B | loop 1 entry only | native 1 |
| C | loop 2 entry only | native 2 |
| D | both entries | chained native 1+2 |

Use separate build directories, same revision, compiler, flags, culling
setting, worker count, RSX settings, frame limiter, CPU/GPU configuration
and save/scene. Confirm native activation in separate profile runs first.
For primary measurement build all four with P5_SPU_OUTLINE_PROFILE=OFF,
unset SPU_KERNEL_CAPTURE_PREFIX/IMAGE/PC/SCOPE and other intrusive tracing.
30 s warmup, 120 s measurement, at least five randomized/alternating
repetitions per configuration. Use actual title FPS and frame times (median,
p95, p99), image 20489 job executions and execution time per job, audio gaps,
render comparisons and failures. Compare job timings only across equal
workloads; accumulated worker time is not wall-clock FPS. Report profile
activation/iteration data separately. If B or C regresses or shows corruption,
keep that loop OFF. Keep production activation OFF until diverse real replay,
Windows integration, correct rendering/audio and repeated same-scene results
are available.

## Tests and limitations

Run tools/test_outline_spu_loop.py --compiler clang, the existing kernel
capture/replay and CMake loop option fixtures, then the normal build/CTest.
New fixture coverage includes pinned chained inputs and profiled native/IRQ
fallback execution. No real captures were uploaded for this PR and the local
container could not resolve GitHub for a full checkout. No game run or
performance result is claimed. Review and run the fixtures before merging.
