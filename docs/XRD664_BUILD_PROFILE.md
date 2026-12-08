# XRD optimization build profile

Use one master build switch:

```sh
cmake -S <title-source> -B <build-dir> -DPS3RECOMP_XRD_OPTIMIZE=ON
cmake --build <build-dir> --config Release
```

Choose the title source and compiler/generator as in the existing build guide.
The switch defaults to OFF. It includes the existing CPU profile and the
additional PR #56 build-time experiments.

| Setting | XRD OFF (unset overrides) | XRD ON (unset overrides) |
| --- | --- | --- |
| Existing PS3RECOMP_OPTIMIZE CPU profile | Legacy setting | ON |
| PS3RECOMP_XRD664_WIDE_VMX | OFF | ON |
| PS3RECOMP_XRD664_SPU_HALFWORD | OFF | ON |
| PS3RECOMP_XRD664_SMALL_DMA | OFF | ON |
| PS3RECOMP_XRD664_SSE_ESTIMATES | OFF | ON (SSE2-compatible compilation) |
| PS3RECOMP_XRD664_LOCK_SHARDS | OFF | ON on Windows |
| PS3RECOMP_D3D12_FRAME_COUNT | 2 | 3 on Windows |

Individual build flags are advanced overrides, not mandatory arguments. ISA
specific code still needs the corresponding compiler target/CPU support.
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

Fixed ISA/AUTO selection, PGO/IPO/LTO experiments, explicit capture manifests,
diagnostics and runtime environment settings remain independent. The profile
does not force AVX2/AVX-512 instructions on unsupported hosts, choose a renderer,
relift already-generated sources, or enable unverified native game loops.
The existing beta-only compiler/source options retain their original scope.

This profile enables experimental code. It is not a claim of a successful
native game build, rendering equivalence or higher FPS. Run the CMake policy
fixture and the native regression tests before enabling all paths in a release.

See [additional hot-path experiments](XRD664_NEXT_HOTPATHS_ROUND2.md) for
independent runtime/generation switches, eligibility and validation.
