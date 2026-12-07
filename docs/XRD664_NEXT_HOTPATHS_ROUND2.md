# XRD664 additional hot-path experiments (PR #56)

The same branch contains bounded implementations of twelve additional optimization
areas. Use a fresh Release build with `-DPS3RECOMP_XRD_OPTIMIZE=ON`.
Rebuild all code after the context-layout change. No additional master build
option is required. Runtime and lifter switches remain explicit, and the new
SSE2 build override inherits the XRD profile. Do not enable all runtime
experiments before individual correctness and performance checks.

| Area | Switch and scope |
|---|---|
| PPU CFG promotion | Generation: PS3RECOMP_PPU_CFG_REGIONS=1; conservative closed loops, no interior external entry, no memory or calls, materialize written GPR/CR/XER values at exit |
| SPURS resource lock | SPURS_JQ_RESOURCE_LOCK=1; allocation/image lifetime lock separated from queue scheduling, not a worker-local allocator |
| PPU reservation counts | PS3RECOMP_PPU_RESV_CONTEXTS=1 plus PS3RECOMP_PPU_RESV_OPEN_COUNT=1 and all generated lifts using --resv-open-count; bounded per-thread context table, conservative fallback on overflow |
| Texture upload arena | RSX_D3D12_TEX_UPLOAD_ARENA=1; 32 MiB persistent mapped upload arena per fence-owned slot, 512-byte placement alignment; dedicated staging fallback |
| Parallel compilation | RSX_D3D12_PARALLEL_COMPILE=1; independent normal/raw vertex shader misses and base VP PSO variants; publication serial; not arbitrary guest-FP PSO compilation |
| SPU PUT list | SPU_DMA_PUT_LIST_RUNS=1; existing explicitly selected private job image (SPU_DMA_FAST_IMAGE), same committed VM region, aligned contiguous eligible transfers, no PUT hook, reservation history or diagnostics |
| SPU waits | SPU_CHANNEL_ADDRESS_WAIT=1; Windows address waits with generation/waiter tracking, existing timeout and condition-variable fallback |
| Overlay indexing | SPU_OVERLAY_EA_INDEX=1; ordered EA candidates, preserves mixed signature precedence (SPU_OVERLAY_SIG_INDEX=1 enables indexed signature lookup) |
| Footprint cache | RSX_D3D12_FOOTPRINT_CACHE=1; bounded exact resource-desc cache with existing size/layout checks |
| RT / shader blob index | RSX_D3D12_RT_INDEX=1, RSX_D3D12_FP_BLOB_INDEX=1; exact identity lookup, original eviction semantics |
| SSE2 estimates | PS3RECOMP_XRD664_SSE_ESTIMATES=ON (inherits master build profile); fi, frest, frsqest, cflts, cfltu, csflt, cuflt; retains existing AVX2 precedence and scalar fallback |
| Audio snapshots | AUDIO_MIX_SNAPSHOT=1; eligible stable-gain stereo or SIMD 8-channel ports (AUDIO_SURROUND_SIMD=1); original accumulation order, unsupported/ramping/diagnostic cases fall back |

## Validation

- Isolated native SSE2 test: compiled the exact committed header (Git blob
  b7083ce74b7705443b66bb39aad5a45af41dd228) with GCC -O2 -msse2 -mno-avx
  -mno-avx2, a minimal u128 harness and scalar formulas/LUTs reconstructed
  from the existing implementation. Passed 29,360,128 lane comparisons:
  all seven operations, all 256 scale values, randomized vectors and edge
  cases. This is not a full repository build or hardware-accuracy proof.
- Extended the repository PPU CFG, CMake profile and SPU float differential
  fixtures; the updated integrated tests have not been run here.
- Prior CMake resolver and isolated masked-hash checks belong to the earlier
  revision; they are not a new full regression result.
- GitHub DNS resolution prevents a local checkout in this environment.
  Windows build, runtime/GPU correctness, concurrent stress and XRD664
  frame-time measurements remain outstanding.

## Required pre-merge checks

Build both profile settings from fresh directories; run CTest and Python
fixtures. Verify eligible/rejected CFG regions and compare resulting registers.
Stress SPURS shutdown and allocations, context switching/reservation overflow,
DMA hooks and overlap, channel stop/wakeup and overlay precedence. Compare
texture contents, arena pressure/fence reuse, footprints, RT replacement and
shader/pipeline publication against the old paths. Compare audio output,
port lifecycle and ring consumption. Test a fixed game scene with one runtime
switch at a time before combined testing. Record p50/p95/p99 frame times,
CPU and GPU timings, hit rates and memory growth. The texture arena may add
64 MiB for two slots or 96 MiB for three slots. Do not interpret implementation
coverage as a measured speedup; narrower eligibility can make paths inactive.
