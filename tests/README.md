# Tests

[Repository](../README.md#architecture) · [Contributing](../CONTRIBUTING.md#running-tests) · [Regression gate](../docs/REGRESSION_GATE.md) · [Tools](../tools/README.md)

The project has both C/C++ test fixtures and Python drivers. Keep the existing paths: CMake targets, include paths and release CI refer to them directly.

| Test area | Location |
| --- | --- |
| Shared runtime / HLE | `tests/test_*.c`, `tests/test_*.cpp` |
| Persistent regression baselines | [baselines/](baselines/) — including the PPU lift-structure audit reference |
| Python test drivers and compiler experiments | [tools/](../tools/) — `test_*.py` |
| SPU instruction semantics, capture and dispatch | [runtime/spu/tests/](../runtime/spu/tests/) |
| Runtime diagnostics | [runtime/diagnostics/tests/](../runtime/diagnostics/tests/) |
| SPURS and PPU scheduling | `tests/test_jq_*`, `tests/test_ppu_*`, [sync_stress/](sync_stress/) |
| Guest/syscall integration | [guest/](guest/), [syscalls/](syscalls/), [torture/](torture/), [run_torture.py](run_torture.py) |
| Fibers and host integration | [fiber_switch/](fiber_switch/), [host_fiber/](host_fiber/) |
| GCM/RSX | [gcm_fifo_jump/](gcm_fifo_jump/), [gcm_reports/](gcm_reports/), [gcm_tile_log/](gcm_tile_log/), [libs/video/tests/](../libs/video/tests/) |
| Codec integration | [libs/codec/tests/](../libs/codec/tests/) |
| Microbenchmarks | [bench/](bench/), [bench_spurs_pm_hop.c](bench_spurs_pm_hop.c) |
| Reconstructor | [game_reconstructor/tests/](../game_reconstructor/tests/) |

For configuration and compiler requirements follow [BUILDING.md](../docs/BUILDING.md). Use the configured CMake build's CTest suite for supported targets, and run the corresponding `python tools/test_*.py` wrapper for individual standalone fixtures. Not every standalone test is registered with CTest.

Keep performance measurements distinct from correctness tests. Never interpret a passing synthetic fixture as evidence of real-title frame rate, synchronization correctness or capture coverage.

The PPU conformance and milestone wrappers generate their temporary drivers, build scripts, executables and logs in the ignored root `scratch/` directory. The directory is created automatically; do not commit its contents.
