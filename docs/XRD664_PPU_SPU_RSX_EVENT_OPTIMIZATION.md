# PPU, SPU, vertex microcode and event flag optimization follow-up

Base for these changes: PR #55 head `598024fb9fedb04e47bf143fcf2182e31a29a92e`.
Existing experimental CPU profile: configure with `-DPS3RECOMP_OPTIMIZE=ON`.
The VMX portion uses the existing `PS3RECOMP_PPU_VMX_SSE2` setting. No new
feature switches are required. Re-lift title PPU/SPU source against the
updated lifters and rebuild; old generated source retains its previous ABI.

| Change | Activation / correctness boundary |
| --- | --- |
| PPU syscall and HLE callsite | Syscalls carry the function entry and precise guest PC. Strong known direct BL/BLA imports carry the caller function and instruction PC, retain LR/DRAIN and keep the import stub registered. Weak, indirect and old generated callers retain host-RA resolution. |
| PPU paged registry | A 16 KiB guest-page shadow on hash misses, 2 MiB root and up to 64 MiB leaf storage on x64; registration/replacement update before existing generation invalidation. Null registration, unaligned address, unallocated page, and exhausted budget fall back to the original hash. Same serialized registration assumption as the original registry. |
| SPU shuffle | Straight-line facts for immediate/control generators and pure GPR ops; clear at branch entries, gaps and context-aware operations. Native SSE4.1 word permutes and predecoded byte shuffles, AArch64 NEON table lookup, original helper on unproven controls or other builds. No LS-constant inference. |
| D3D12 VP metadata | 256-byte generation blocks, only for the process-lifetime legacy FIFO walker's own state. Scalar/full/bulk upload paths mark changed ranges. Exact comparison remains for unknown state, changed range, identity or revision mismatch. Coarse blocks may invalidate extra entries. |
| VMX multiply-accumulate | Five modular SSE2 multiply-accumulate helpers; endian and alias-safe operations, unsigned modular scalar fallback. Saturating operations retain their original scalar/VSCR paths. |
| Event flags | Stack-owned per-waiter CVs signal currently matching AND/OR predicates. Clear modes recheck under lock; cancellation wakes all, timeout and result handling retained. Native CV initialization failure uses shared CV. Destruction now returns EBUSY for queued waiters instead of destroying a live native lock. Table-to-flag lock order pins admission; this adds a global-lock cost that requires measurement. |

## Validation actually performed in the Linux container

A full checkout failed (`github.com` DNS resolution); connector-fetched
source excerpts and complete small files were used for isolated tests.
No game code was generated or executed. GCC and Clang x86-64:

- Exact Git blob SHA matches for the complete paged-registry header/test,
  VP generation/upload/bulk headers/test, and Python shuffle proof/test.
  Registry budget/alignment/replacement/disable checks passed on both
  compilers. VP generation tests passed for native and forced scalar bulk
  paths on both compilers. Python shuffle proof: 3 tests, including all
  256 selectors, passed.
- Exact FNV-1a checksums for the copied VMX helper regions and committed
  differential test; isolated header fixture used an unused permute-header
  stub. Five modular ops × 20,000 inputs × four alias/output variants
  passed under each compiler with SSE2 and forced scalar, UBSan enabled.
- Exact FNV-1a checksums for copied SPU shuffle regions and committed
  differential test; isolated header fixture supplied the u128 layout
  and existing vector load/store helpers. 50,000 trials of general and
  word-broadcast shuffles passed with SSE4.1 and scalar builds on each
  compiler, UBSan enabled. ARM64 NEON remains untested.

## Full-checkout validation required before enabling in gameplay

Run the CMake test targets and Python fixtures:

```sh
ctest --test-dir <build> --output-on-failure -R '^(ppu_paged_registry|ppu_hle_toc|ppu_static_callsites|spu_const_shuffle|spu_const_shuffle_proof|rsx_vp_generation|vmx_msum|vmx_msum_scalar|sys_event_flag_targeted)$'
```

The real HLE dispatcher/callsite emission, full PPU registration/dispatch,
RSX command walker/D3D12 pipeline, event flag synchronization fixture,
Windows builds, ARM64 and title-generated translation units have not been
executed locally. Verify the serialized registration and sole-writer state
assumptions in the title build. The new event-flag test uses actual syscalls
and exercises AND, OR, clear, cancellation, timeout and destruction. Verify
clear-all, overlapping waiters, external producer paths and cancellation
races in real gameplay before enabling the profile.

No FPS, frame-time, or audio improvement is claimed. Measure same-scene
baseline/optimized runs, including tail latency, memory footprint, wait
contention and audio holes. Keep PR draft until full integration checks.
