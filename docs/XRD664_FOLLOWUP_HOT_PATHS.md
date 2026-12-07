# XRD664 follow-up hot paths

Continuation of PR #55 from 567387c5. These are experimental source changes, not measured gameplay wins. Keep the existing optimization profile and existing scalar/slow-path fallbacks; regenerate lifted title sources for LS shuffle specialization.

| Area | Implementation and limits |
| --- | --- |
| Shared draw engine | VP generation-qualified size, input-mask, branch-bit and hash metadata. FP metadata uses exact instruction snapshots with separate constant refresh and exact seeded structural key. Only bounded readable linear programs enter the cache; large, tiled or uncertain sources retain the original path. |
| PPU indirect dispatch | Known registered targets share the original execution/trampoline helper, with the full diagnostic/recovery path retained for unresolved targets and explicit diagnostic modes. |
| Profiler inverse registry | Mutex-protected build/publication and registration generation; thread-local cache invalidation. Exception resolver uses nonblocking acquisition and avoids same-thread reentrancy. This does not make normal concurrent function-registry mutation safe beyond its existing serialized-registration contract. |
| JobQueue admission | Narrower than originally proposed: after immutable descriptor/binary snapshot, nonblocking asynchronous copy pushes can reject proven full/busy/abort cases before guest descriptor allocation. Preserve validation and host-allocation precedence; defer ambiguous shutdown/allocator-failure cases. The earlier rejection linearization and additional lock on successful copy submissions require measurement. |
| JobQueue IDs | Bounded exact pending/completed ID-to-slot index; wrap duplicates retain lowest original completed slot, overflow/unsupported keys fall back to scans. |
| MFC context access | Private host-job owner memo qualified by registry generation and identity; read-only context latches skip lookup only after qualification. No assumption that arbitrary recycled context memory stays live. |
| SPU LS shuffle | Guess a mask from image bytes for lqa/lqr; preserve the actual load and compare every selector byte before taking the constant shuffle. Mismatch takes generic shufb. No LS immutability assumption. |
| Texture state | Extend existing per-unit decoded-state cache with derived shader features and vertex texture mask. Invalidation remains tied to method writes, not texture-content validation. |
| VMX | SSE2 saturating vmhaddshs, vmhraddshs, vmsumuhs, vmsumshs; exact exceptional PMADDWD case, sticky VSCR SAT and scalar fallback. |
| Event flags | Pin slot before releasing table lock; acquire per-flag lock afterwards. Destruction retires and waits for pins, still EBUSY for queued waiters; no global table lock while contending on a flag. |

## Verification actually performed

- JobQueue index: complete Git blob-verified header and test; GCC and Clang, 100,000 operations each with UBSan.
- SPU shuffle proof/emission: complete Git blob-verified Python module and test; 4/4 passed, including guessed masks and overwrite invalidation.
- Saturating VMX: Git blob-verified test and FNV-1a checksum-matched excerpts of the relevant helpers, compiled as an isolated header fixture (unused permute include stubbed). GCC and Clang, SSE2 and forced scalar, UBSan; 50,000 trials per build, four operations and four output/alias arrangements, all passed.
- Added native SPU guard checks, FP derived-metadata refresh/seed checks and event-flag reuse checks to repository fixtures; these integrated fixtures have not been executed here.

Full checkout is blocked by DNS resolution of github.com in the execution container. Full CMake builds, optimized/unoptimized integration, real concurrent event-flag/JobQueue/MFC lifetime tests, Windows/ARM64 builds, relifted title compilation and XRD664 gameplay A/B are outstanding. No FPS, frame-time, contention or playback improvement is claimed.

## Before merge

Build both optimization profiles, run the full test suite including the new VMX/JobQueue index tests, exercise diagnostic and unresolved PPU dispatch, compare draw-state/shader keys and rendered frames, stress concurrent event destruction/reuse and MFC context cleanup, and benchmark rejected versus accepted copy submissions. Keep the PR draft until validated.
