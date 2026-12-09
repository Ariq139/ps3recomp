# Tools

[Repository](../README.md#architecture) · [Tool reference](../docs/TOOLS.md) · [Test index](../tests/README.md)

Run the Python commands from the repository root using the existing `python tools/<script>.py` interface. The flat command and test paths are kept for CMake, release CI, Python imports and external port compatibility.

## Recompilation pipeline

| Stage | Entry points |
| --- | --- |
| Unwrap and inspect | [unfself.py](unfself.py), [elf_parser.py](elf_parser.py), [elf_symbols.py](elf_symbols.py), [prx_analyzer.py](prx_analyzer.py) |
| PPU disassembly and analysis | [ppu_disasm.py](ppu_disasm.py), [find_functions.py](find_functions.py), [callgraph.py](callgraph.py) |
| PPU lifting and loader | [ppu_loader.py](ppu_loader.py), [ppu_lifter.py](ppu_lifter.py), [ppu_function_splice.py](ppu_function_splice.py) |
| SPU extraction | [extract_spu_images.py](extract_spu_images.py), [extract_jobmods.py](extract_jobmods.py), [inventory_spu_jobs.py](inventory_spu_jobs.py), [wrap_spu_elf.py](wrap_spu_elf.py) |
| SPU analysis and lifting | [spu_disasm.py](spu_disasm.py), [find_spu_functions.py](find_spu_functions.py), [spu_lifter.py](spu_lifter.py), [lift_jobmods.py](lift_jobmods.py), [build_spu_workloads.py](build_spu_workloads.py) |
| NID and module linking | [nid_database.py](nid_database.py), [gen_imports.py](gen_imports.py), [gen_hle_nids.py](gen_hle_nids.py), [generate_stubs.py](generate_stubs.py), [prx_relocate.py](prx_relocate.py) |
| Readable and reverse-engineering views | [ppu_readable.py](ppu_readable.py), [spu_decompiled_view.py](spu_decompiled_view.py), [build_spu_readable_view.py](build_spu_readable_view.py), [ghidra/](ghidra/), [export_spu_ghidra_inputs.py](export_spu_ghidra_inputs.py) |

## SPU and PPU optimization experiments

| Purpose | Entry points |
| --- | --- |
| Candidate discovery | [discover_spu_loop_candidates.py](discover_spu_loop_candidates.py), [build_spu_regions.py](build_spu_regions.py), [register_regions.py](register_regions.py) |
| Pure-kernel transforms | [outline_spu_loop.py](outline_spu_loop.py), [promote_spu_kernel.py](promote_spu_kernel.py), [spu_region_opts.py](spu_region_opts.py), [spu_const_shuffle.py](spu_const_shuffle.py) |
| Replay and ISA variants | [spu_kernel_replay.py](spu_kernel_replay.py), [multiversion_spu.py](multiversion_spu.py), [spu_opt_flags.py](spu_opt_flags.py) |
| PPU memory optimization | [ppu_memory_runs.py](ppu_memory_runs.py) |

## Diagnostics and verification

| Task | Entry points |
| --- | --- |
| Performance reports | [frame_latency_report.py](frame_latency_report.py), [jq_trace_report.py](jq_trace_report.py), [ftrace_report.py](ftrace_report.py) |
| Audit generated code | [lift_audit.py](lift_audit.py), [disasm_audit.py](disasm_audit.py), [endian_audit.py](endian_audit.py), [hle_abi_audit.py](hle_abi_audit.py), [audit_guest_ptrs.py](audit_guest_ptrs.py) |
| Cross-check and instrumentation | [compare/](compare/), [rpcs3_probe/](rpcs3_probe/), [instrument_kernel.py](instrument_kernel.py), [instrument_policy.py](instrument_policy.py) |
| Regression suite | [regress.py](regress.py), [regress_ports.toml](regress_ports.toml), [regress/](regress/), [harness/](harness/) |
| Smoke checks and policy | [check_ppu_scaffold.py](check_ppu_scaffold.py), [make_smoke_elf.py](make_smoke_elf.py), [check_public_tree.py](check_public_tree.py), [fetch_sdk_pins.py](fetch_sdk_pins.py), [gen_diagnostics_index.py](gen_diagnostics_index.py) |

Additional support directories: [host_window/](host_window/) and [libsre/](libsre/). The [full tool reference](../docs/TOOLS.md) covers command syntax and output formats.

## Tests

The `test_*.py` scripts remain here because release CI discovers them in this directory. Use the [test index](../tests/README.md) to locate subsystem tests. Run a single wrapper explicitly rather than importing all scripts: many are executable test drivers, not import-safe test modules.

Generated work directories, raw captures, local logs and backups should stay outside tracked tool sources.
