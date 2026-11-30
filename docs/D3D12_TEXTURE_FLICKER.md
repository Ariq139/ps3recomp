# D3D12 texture flicker isolation

The legacy D3D12 resident texture cache samples four bytes at intervals; even
unchanged sampled bytes can hide a guest texture rewrite. These diagnostics
are opt-in and do not change the normal rendering defaults.

Use a fresh PowerShell session for each run (retail executable shown; use
xrd664.exe for the prototype), the same save/scene and camera motion.

1. Baseline: run the executable normally.
2. Exact level-zero texture validation:

       $env:TEX_VALIDATE_EXACT = "1"
       .\Persona5.exe

   Resident entries compare the actual source bytes copied for level-zero
   decoding, including all six cube faces. Cube mip-chain gaps are not copied.
   Snapshot memory is limited to 128 MiB in total. Missing/oversize/unreadable
   snapshots cannot hit the cache in this mode. The legacy path still handles
   uploads when a snapshot cannot be captured. The log reports a limited number
   of rejected legacy sparse hits for 2D textures and unavailable snapshots.
   Full comparison costs memory bandwidth; do not interpret FPS as a benchmark
   of the normal build.
3. True no-reuse test:

       $env:TEX_NOCACHE = "1"
       $env:TEX_UPLOAD_FAILDBG = "32"
       .\Persona5.exe

   Skips the hint and index hit paths and refuses linear-scan hits. Prior draws'
   used slots cannot be overwritten. This may exhaust the 512 slots when a
   scene has many repeated binds; missing textures then make the test
   inconclusive. Exact mode is preferable. No-reuse takes precedence if both
   switches are set.
4. If exact mode makes no difference, test each of the following separately:
   RSX_GPU_VERTEX_FETCH=0, RSX_D3D12_INDEX_CACHE=0,
   RSX_D3D12_SAMPLER_KEY_CACHE=0, RSX_D3D12_LAST_PSO=0,
   RSX_D3D12_SRV_BATCH=0, RSX_D3D12_STATE_CACHE=0.

Do not combine with texture-content debug painting/remapping overrides.
The legacy D3D12 resource currently uploads mip 0 only; fine-pattern shimmer
with distance may instead be a mip/LOD issue. The snapshot is taken at upload
time, not guest draw submission; it does not solve late guest writes, depth
surface aliasing, depth-bounds or polygon-offset semantics. Guest writes must
still obey the existing publication/synchronization contract; VirtualQuery
is a readability check, not a pin against concurrent unmapping.

Regression: the portable fixture checks all single-byte mutations in an 8 KiB
span, cube face gaps, tail bytes, mode precedence, bounds and snapshot budget.
It does not exercise D3D12 command-list execution or reproduce a title issue.

## Layout-aware depth cache (experimental)

Run a separate A/B test, with texture exact validation and no-reuse disabled:

    $env:RSX_D3D12_DEPTH_LAYOUT = "1"
    .\Persona5.exe

The default still groups depth attachments by address. With the switch set,
attachments at the same address but with different depth formats (D16 vs
D24S8) or pitches are separated, and a draw uses its own preallocated slot.
Texture alias lookup selects the most recently recorded depth writer at the
address; allocation order alone does not make a layout newer. The log reports
a bounded number of layout splits and allocation failures. Pool exhaustion
still falls back to the legacy DSV, so an attachment-unavailable message
makes the comparison inconclusive. This is not full memory-alias emulation:
writes through one layout are not converted into the other layout, overlapping
address ranges and surface growth/preservation still need work. Prefer scenes
where the guest clears the new layout before writing it.

Two correctness changes are active regardless of this switch: reserve all
existing depth attachments needed by the frame before allocating new ones,
and suppress stencil clears on D16 targets. The portable depth fixture
checks grouping, format/pitch separation, max dimensions, serial selection,
capacity and D16 clear masks. It does not execute D3D12 command lists.

## Mipmap uploads and aligned texture footprints

The default still uploads only the base level, but now uses D3D12
GetCopyableFootprints for valid subresource placement (including small cube
faces), allocates sufficient staging space and does not reuse an uninitialized
texture after a failed allocation/map.

Test separately in a fresh PowerShell session:

    $env:RSX_D3D12_MIPMAPS = "1"
    .\Persona5.exe

The experimental mode uploads the declared mip chain up to the actual
texture dimensions, including every cube face. The existing texture layout
and decoder handle compressed, packed, pitched and swizzled formats. SRVs
expose all uploaded levels. Multi-level uploads use exact source snapshots
automatically so a rewrite of a lower mip cannot hit an unchanged base-level
checksum; the existing 128 MiB cap applies. An unavailable snapshot means
no reuse. An unreadable source chain is rejected, not read beyond its mapped
pages. Use TEX_UPLOAD_FAILDBG=32 to diagnose missing textures. More than one
level increases upload, memory and validation costs; measure independently.
This does not implement mip generation for render-target aliases or additional
sampler/LOD semantics. No GPU gameplay validation yet.

Portable mip-plan tests cover pitched source spans, cube alignment, overflow,
tiny BC copy placements, overlap, and row-pitch bounds. Windows integration
still needs a successful build and scene comparison.
