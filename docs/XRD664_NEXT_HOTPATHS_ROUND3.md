# XRD664 hot-path experiments, round three (PR #56)

These experiments extend the same XRD optimization branch. Continue to use
a fresh Release build with `-DPS3RECOMP_XRD_OPTIMIZE=ON`. No new master build
switch is needed. Runtime and generation-time switches remain explicit.
The AVX2 paths require an appropriate compiler target and compatible host.

| Area | Switch and scope |
|---|---|
| SPU DMA submit | `SPU_DMA_FAST_SUBMIT=1`, with a selected eligible private `SPU_DMA_FAST_IMAGE`; ordinary GET/PUT only, diagnostics and repeat watchdog retained |
| SPU leaf functions | Generation-time `PS3RECOMP_SPU_INLINE_LEAVES=1`; short proven integer leaves; original call-depth, drain and return/overlay bracket retained |
| SPURS ready queues | `SPURS_JQ_DISPATCH_HEADS=1` and `SPURS_JQ_READY_HEADS=1`; ready head index under existing pool lock, oldest runnable sequence and barrier predicates retained |
| SPU LS reset | `SPU_JOB_RESET_WRITE_WATCH=1`; Windows private pooled write-watch allocations, clear dirty LS page intersections, retain ordinary allocation/reset fallback |
| D3D12 feedback | `RSX_D3D12_FEEDBACK_REUSE=1`; command-list-local validity, invalidated by writes and relevant state changes; conservative fallback and diagnostic exclusions |
| GCM scaling | `GCM_NV3089_SIMD_SCALE=1`; AVX2 32-bit staged-row gathers and eligible aligned disjoint linear local-to-local transfers; original scalar per-pixel VM store hooks retained |
| D3D12 barriers | `RSX_D3D12_SAMPLE_BARRIERS=1`; independent sampled color/depth transitions only, combines pixel/nonpixel read requirements; copy, attachment and UAV ordering unchanged |
| D3D12 depth index | `RSX_D3D12_DEPTH_INDEX=1`; EA bucket candidates, exact layouts, existing newest-write serial and tie ordering; invalidated on resource lifecycle changes |
| Texture decoding | Existing `RSX_TEXTURE_WIDE_SIMD=1`; AVX2 4x2 Morton tiles for eligible 32-bit 0x85/0x9e formats, original fallback retained |
| LV2 timed mutex | `PS3RECOMP_MUTEX_ADDRESS_WAIT=1`; Windows address notifications on final unlock and condition-wait unlock, existing deadline and submillisecond fallback |
| Shared RSX constants | `RSX_ENG_CONSTANT_DIRTY=1` tracks 256-byte bank chunks; `RSX_ENG_CONSTANT_REUSE=1` reuses exact Metal staging ranges and Vulkan batch UBO ranges; no legacy D3D12 backend change |

## Validation

Isolated native fixtures were compiled using GCC from copies of the committed
headers/tests, verified by Git blob hashes:

- Depth candidate lookup: 524,288 comparisons with the reference scan passed.
  Index header `fa062be4c9c2a3402102b923585a753cd70d820e`, layout header
  `789f4acaa4178ee72a09d1d591a9e0f3a4f1a615`, test
  `7735152eb2e4c2cdad2853487fef301061f87824`.
- Texture SIMD: both AVX2 and SSE2-only builds passed the existing 327,680
  packed-texel and 262,144 Morton tile checks. AVX2 also passed 262,144
  wide-tile comparisons with two SSE2 tiles, including byte order and padding.
  Header `6ef6489f04be81f8436dd9da7f4fe3f48e3f2556`,
  test `83db81e986229d7d01863098d0c81d5d6d3aa754`.
- Ready queue: 65,536 simulated dispatches matched the ordered scan, including
  barriers, with the exact header
  `b0e7faa5aa4981d1fb1a6db35055ad94322cc3cc` and test
  `35cf7d10eb259290727b8627e91dc3a385505922`. This checks deterministic
  eligibility/order, not concurrent worker execution.

Windows LS write-watch and leaf eligibility fixtures were added but not
executed here. GitHub DNS resolution prevented a complete local checkout.
No integrated Windows/Linux build, race stress, GPU execution or game FPS
measurement has been completed.

## Boundaries and next checks

The ready-queue change does not replace worker wake broadcasts or ownership
policy. The leaf path intentionally preserves the drain bracket. GCM scaling
does not batch guest stores, and wide Morton decoding does not add AVX-512
or every possible texture format. The constant reuse implementation is
limited to the staging/ring lifetime of the shared backends.

Keep the PR draft pending integrated builds and regression checks. Run the
new CTest targets and Python leaf fixture, stress timed mutexes, scheduler
barriers and pooled LS reuse, compare GCM/texture output and D3D12 GPU
validation captures, and check Metal/Vulkan constant lifetime on flush and
wrap. Measure XRD664 frame times one option at a time before combined tests.
No measured FPS improvement is claimed.
