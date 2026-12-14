# XRD optimization build profile

Use one master build switch:

```sh
cmake -S <title-source> -B <build-dir> -DPS3RECOMP_XRD_OPTIMIZE=ON
cmake --build <build-dir> --config Release
```

Choose the title source and compiler/generator as in the existing build guide.
The switch defaults to OFF. It includes the existing CPU profile and the
additional PR #56 build-time experiments and the PR #63 SPU lane
optimizations. The profile remains experimental.

| Setting | XRD OFF (unset overrides) | XRD ON (unset overrides) |
| --- | --- | --- |
| Existing PS3RECOMP_OPTIMIZE CPU profile | Legacy setting | ON |
| PS3RECOMP_XRD664_WIDE_VMX | OFF | ON |
| PS3RECOMP_XRD664_SPU_HALFWORD | OFF | ON |
| PS3RECOMP_XRD664_SMALL_DMA | OFF | ON (constant-length copies and single-line coherent PUTs) |
| PS3RECOMP_XRD664_SSE_ESTIMATES | OFF | ON (SSE2-compatible compilation) |
| PS3RECOMP_XRD664_AVX2_ESTIMATES | OFF | ON (AVX2 TUs only; FREST/FRSQEST lookup) |
| PS3RECOMP_XRD664_AVX2_INT_TO_FLOAT | OFF | ON (AVX2 TUs only) |
| PS3RECOMP_XRD664_SSE_FLOAT_COMPARE | OFF | ON (SSE2 TUs only) |
| PS3RECOMP_XRD664_X86_BYTE_MASKS | OFF | ON (SSE4.1 TUs; byte permutations and insertion controls) |
| PS3RECOMP_XRD664_AVX2_FLOAT_MUL | OFF | ON (AVX2 TUs only) |
| PS3RECOMP_XRD664_AVX2_FLOAT_ADD | OFF | ON (AVX2 TUs only; FA/FS fallback) |
| PS3RECOMP_XRD664_AVX2_FMA_PACK | OFF | ON (AVX2 TUs without fast math) |
| PS3RECOMP_XRD664_AVX2_FMA_EXTENDED | OFF | OFF (explicit experiment; requires AVX2 FMA pack) |
| PS3RECOMP_XRD664_RESET_SIMD_MATCH | OFF | OFF (explicit experiment; long reset-cache keys) |
| PS3RECOMP_XRD664_AVX2_FLOAT_TO_INT | OFF | ON (AVX2 TUs only) |
| PS3RECOMP_XRD664_X86_INTEGER_LANES | OFF | ON (SSE4.1 TUs only; quadword bit shifts/rotate, CLZ, dynamic bit masks/gathers, selected halfword multiplies/MPYHHA, SUMB, XSWD, CGX/BGX) |
| PS3RECOMP_XRD664_LOCK_SHARDS | OFF | ON on Windows |
| PS3RECOMP_D3D12_FRAME_COUNT | 2 | 3 on Windows |

Individual build flags are advanced overrides, not mandatory arguments. ISA
specific code still needs the corresponding compiler target/CPU support.
The AVX2 estimate lookup experiment has a separate OFF override because
gather and dependent-chain costs vary across CPU microarchitectures.
The FA/FS fallback experiment is also independently reversible; a synthetic
ordinary-only dependent chain regressed slightly despite unchanged admission
and fast-path arithmetic.
On Windows, sharding defaults to using the SPU line index; the runtime
environment PS3RECOMP_SPU_LINE_INDEX=0 restores the global lock path. Triple
buffering retains the fences but allocates additional per-slot resources.

The old PS3RECOMP_OPTIMIZE switch retains its CPU-only behavior when the new
profile is OFF. When XRD is ON the old CPU group is included, without changing
the old cached value. Explicit per-feature values win. Defaults are resolved
again at each configure, not frozen into new per-feature cache entries.

For an existing build directory configured with PR #56's previous independent
options, old cached OFF values and a cached frame count of 2 still count as
explicit overrides. Use a fresh build directory or clear only the overrides
you intend to inherit, e.g.:

```sh
cmake -S <title-source> -B <build-dir> -DPS3RECOMP_XRD_OPTIMIZE=ON \
  -UPS3RECOMP_XRD664_WIDE_VMX -UPS3RECOMP_XRD664_SPU_HALFWORD \
  -UPS3RECOMP_XRD664_SMALL_DMA -UPS3RECOMP_XRD664_LOCK_SHARDS \
  -UPS3RECOMP_D3D12_FRAME_COUNT -UPS3RECOMP_XRD664_SSE_ESTIMATES
```

For A/B testing, explicitly set any individual feature OFF (or set the frame
count to 2). Restore profile inheritance by removing the corresponding cache
entry with -U. For a full baseline also turn the legacy CPU-only switch OFF.

### SPU runtime and generation profile

With the build profile ON, the same PUBLIC compile definition provides
defaults for the following runtime switches (no process-environment mutation
by the resolver):

- SPURS_JQ_SHARE_IMAGES, SPURS_JQ_ALLOC_RECYCLE, SPURS_JQ_WORKER_MAILBOX,
  SPURS_JQ_HEADER_MAILBOX
- SPURS_JQ_WAIT_BOOST, SPURS_JQ_LAZY_BOOST
- SPU_MFC_PRIVATE_ENGINE, SPU_JOB_SKIP_EMPTY_COH_UNREGISTER,
  SPU_JOB_RESET_WRITE_WATCH (the existing Windows-only path)
- SPU_JOB_DIRECT_STAGE (complete immutable 128/256-byte descriptor headers and lists)

The Windows write-watch reset now clears only the dirty LS suffix after
the next image's exact, validated prefix. That prefix is fully staged
after resetting the watch, so its writes participate in the next reset.
No new runtime flag; SPU_JOB_RESET_WRITE_WATCH=0 still disables the entire
write-watch experiment.

An explicit individual environment value (including empty) wins. The
existing SPURS_JQ_IMAGE_CACHE group also wins for its mapped image switches.
Next comes the environment PS3RECOMP_XRD_OPTIMIZE=1 or =0; if absent,
the compiled ON profile provides the default. Invalid explicit group values
fall back to the original caller/title default, not forced ON. A baseline
build without any group preserves prior defaults. To disable the runtime
subset while keeping compiled SIMD features, set PS3RECOMP_XRD_OPTIMIZE=0
before launching. This is not a full baseline: individual overrides,
other groups, and existing title defaults still apply.

SPU_JOB_DIRECT_STAGE decodes the header directly from a complete immutable
128/256-byte descriptor snapshot without 32-bit EA wrap, and removes
repeated snapshot-bound checks from the existing uncoalesced cache/input
staging loops when the complete list fits. The original per-field header
reader and list reader remain as fallbacks. It retains all guest payload
reads, copy order and layout arithmetic. Explicit 0 restores the previous
readers. SPU_JOB_PLAN_CACHE and SPU_JOB_COALESCE_DMA
remain independent opt-ins: the revised borrowed-plan cache is faster
than the previous cached path in synthetic unmerged-list tests, but
a direct uncached loop remains faster there. No automatic change to
the staging or MFC ordering policy.

For an explicit re-lift, set the same environment group before invoking the
existing generation command (retain its source, function bounds and symbol
prefixes):

```powershell
$env:PS3RECOMP_XRD_OPTIMIZE = '1'
# Run the existing verified SPU generation command.
```

This enables PS3RECOMP_PROMOTE_SPU_GPRS, PS3RECOMP_SPU_EXTRA_REGIONS,
PS3RECOMP_SPU_CFG_REGIONS, PS3RECOMP_SPU_CFG_ENTRY_LIVENESS and
PS3RECOMP_SPU_LS_GPR_REGIONS by default. The last pass also requires the
straight-line GPR promotion switch; its fast arm is only active in
private, interrupt-disabled job contexts with LS probes already compiled
out using the independent PS3RECOMP_SPU_LS_PROBES=OFF build override.
The default probe setting remains ON; XRD never disables diagnostics.
Individual generation environment values override the group. The CMake
fresh-generation helper also passes the group to the lifter for an ON build
unless the environment explicitly overrides it. Existing --optimize CLI
semantics are unchanged. Pre-existing lifted source is NOT regenerated by
this option; generation flags only affect a new lift. The new native SIMD
helpers work on existing lifts after rebuilding.

Fixed ISA/AUTO selection, PGO/IPO/LTO, worker counts, explicit dependency
scheduler and its wake/prefix policies, separate renderer experiments,
capture manifests, diagnostics (including per-image CPU sampling), and
title-specific loop experiments remain independent. The profile does not
force AVX2/AVX-512 on unsupported hosts, choose a renderer, change guest
synchronization or enable unverified native game loops. The existing
beta-only compiler/source options retain their original scope.

This profile enables experimental code. It is not a claim of a successful
native game build, rendering equivalence or higher FPS. Run the CMake policy
fixture and the native regression tests before enabling all paths in a release.

See [additional hot-path experiments](XRD664_NEXT_HOTPATHS_ROUND2.md) for
independent runtime/generation switches, eligibility and validation.


### Standalone production-header regression matrix

The SPU arithmetic checks do not require the full runtime, graphics SDK
or a lifted title. From the repository root, on x86-64 GCC/Clang:

```sh
cmake -S tests/xrd_spu_profile -B build/xrd-spu-check -DCMAKE_BUILD_TYPE=Release -DPS3RECOMP_XRD_OPTIMIZE=ON
cmake --build build/xrd-spu-check --config Release
ctest --test-dir build/xrd-spu-check -C Release --output-on-failure

cmake -S tests/xrd_spu_profile -B build/xrd-spu-check -DPS3RECOMP_XRD_OPTIMIZE=OFF
cmake --build build/xrd-spu-check --config Release
ctest --test-dir build/xrd-spu-check -C Release --output-on-failure
```

The matrix uses the same resolved SPU compile definitions as
ps3recomp_runtime and checks the actual production header's ISA/feature
include guards. Explicit individual feature overrides still apply.
It exercises float arithmetic/comparisons across four host rounding
modes, integer helpers, and estimates/conversions. With XRD ON it
registers nine tests; with default OFF, seven (SSE estimates are not
registered when their implementation is disabled). A separate baseline
launcher skips unsupported SSE4.1/AVX2 bodies rather than executing
unsupported instructions; IPO is disabled across this boundary.
The ordinary existing paired-FMA dispatcher is disabled for these
tests so they exercise the individual SPU helpers. The same tests
are registered by PS3RECOMP_BUILD_TESTS (prefix xrd_spu_).
These are arithmetic regressions, not runtime DMA/queue or FPS tests.


### Strict ON/OFF regression runner

With CMake/CTest 3.21 or newer, use the standalone runner to configure
the real-header matrix ON, build and test it, then reconfigure the same
build OFF and repeat. Use a fresh output directory per compiler/run:

```sh
CC=clang python3 tools/run_xrd_spu_profile.py --build-dir build/xrd-check-clang --jobs 2
CC=gcc python3 tools/run_xrd_spu_profile.py --build-dir build/xrd-check-gcc --jobs 2
```

The runner explicitly disables the legacy-only profile, retains separate
JUnit reports, requires exactly nine ON and seven OFF tests, and rejects
failures, missing/extra/duplicate tests and skipped tests by default.
It still attempts OFF after an ON failure, and returns nonzero if either
phase fails. On an older local CPU, `--allow-isa-skips` permits only the
existing SSE4.1/AVX2 launchers' explicit return-77 skips; those are
reported separately, not counted as executed passes. CI does not use
this exception.

The dedicated XRD SPU profile regression workflow automatically runs
on pushes to the PR #63 head branch only, with GCC and Clang on Linux;
it can also be manually dispatched where GitHub permits. It checks the
option mapping, strict result gate, and real-header matrix. Existing
disabled platform workflows are untouched. A passing result covers
the standalone arithmetic regression, not the Windows runtime, job
synchronization or gameplay performance.


### Additional explicit FMA experiment

`-DPS3RECOMP_XRD664_AVX2_FMA_EXTENDED=ON` together with
`PS3RECOMP_XRD664_AVX2_FMA_PACK=ON` enables full-range SIMD FMA,
FMS and FNMS in existing AVX2 translation units without fast math.
It checks operand encodings before native float conversion and widens
nonordinary SPU values directly to finite binary64 or positive zero.
Rebuild only. This switch deliberately does NOT inherit XRD ON:
ordinary dependent synthetic chains regressed while exceptional
inputs improved. Use title-specific A/B measurements before enabling
it for a release. The ordinary pack implementation and all other
ISA paths remain available. Explicit opt-in registers the
`xrd_spu_fma_extended_avx2` production-wrapper test in the standalone
matrix; the strict default ON/OFF runner remains nine/seven tests.


### Additional explicit SPURS reset-cache experiment

`-DPS3RECOMP_XRD664_RESET_SIMD_MATCH=ON` enables vectorized reset
geometry matching in existing x86 SSE2/AVX2 GCC/Clang translation
units. It is relevant only when `SPU_JOB_PLAN_CACHE=1` and
`SPU_JOB_RESET_RANGES=1` select reset-plan caching for immutable job
descriptors and write-watch reset has not already succeeded. Only
complete validated 256-byte descriptors with at least 16 input
entries are considered for SIMD matching. Cache entries, short lists,
possible address wraps and skipped/zero-EA cases retain scalar
matching. The staging key, replacement policy, reset plan and actual
LS clearing/copies are unchanged. No new ISA requirement or re-lift.
It deliberately does not inherit XRD ON because short and cache-miss
heavy synthetic workloads can regress. Enable it only after a
representative title A/B. Explicit opt-in also registers two additional
standalone tests, `xrd_spu_reset_match_sse2` and
`xrd_spu_reset_match_avx2`; the default strict nine/seven test counts
remain unchanged.
