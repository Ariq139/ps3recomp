# Documentation

[Repository](../README.md#architecture) · [Tools](../tools/README.md) · [Tests](../tests/README.md) · [Archive](../archive/README.md)

Start with the user guides; use subsystem references for implementation details. Performance reports describe individual experiments and revisions, not blanket claims about the current build. Existing filenames and direct links remain stable.

## Start here

- [Getting Started](GETTING_STARTED.md)
- [Building](BUILDING.md)
- [FAQ](FAQ.md)
- [GAME Porting Guide](GAME_PORTING_GUIDE.md)
- [Custom Modules](CUSTOM_MODULES.md)
- [Proto Builds](PROTO_BUILDS.md)
- [Platform Abstraction](PLATFORM_ABSTRACTION.md)
- [Architecture](ARCHITECTURE.md)

## Recompilation and execution

- [Tools](TOOLS.md)
- [PPU Recomp](PPU_RECOMP.md)
- [SPU Lifter](SPU_LIFTER.md)
- [SPU Fallback](SPU_FALLBACK.md)
- [SPU Context Registries](SPU_CONTEXT_REGISTRIES.md)
- [SPU Interpreter Lifted Handoff](SPU_INTERPRETER_LIFTED_HANDOFF.md)
- [SPU TASK Dispatch Ownership](SPU_TASK_DISPATCH_OWNERSHIP.md)
- [spu resident interpreter rejoin](spu-resident-interpreter-rejoin.md)
- [spu fnms zero extended design](spu-fnms-zero-extended-design.md)
- [PPU Callback Lifetime](PPU_CALLBACK_LIFETIME.md)
- [Firmware LLE](FIRMWARE_LLE.md)
- [Runtime](RUNTIME.md)

## HLE, LV2 and scheduling

- [Modules Reference](MODULES_REFERENCE.md)
- [Module Status](MODULE_STATUS.md)
- [NID System](NID_SYSTEM.md)
- [SYSCALLS](SYSCALLS.md)
- [CELLFS VFS ROOT](CELLFS_VFS_ROOT.md)
- [FS AIO Worker](FS_AIO_WORKER.md)
- [Lwcond Event MODE](LWCOND_EVENT_MODE.md)
- [SPURS Scheduling](SPURS_SCHEDULING.md)
- [SPURS TASK EXIT CODE Initialize](SPURS_TASK_EXIT_CODE_INITIALIZE.md)
- [spurs task signal wake](spurs-task-signal-wake.md)
- [Sysmodule Unload Module EX](SYSMODULE_UNLOAD_MODULE_EX.md)
- [SAIL BOOT Callback](SAIL_BOOT_CALLBACK.md)
- [Native OSK](NATIVE_OSK.md)
- [Online](ONLINE.md)

## Graphics and RSX

- [RSX Graphics](RSX_GRAPHICS.md)
- [RSX Fragment Program](RSX_FRAGMENT_PROGRAM.md)
- [RSX GPU Vertex Fetch](RSX_GPU_VERTEX_FETCH.md)
- [D3D12 Texture Flicker](D3D12_TEXTURE_FLICKER.md)
- [Depth24 Rounding](DEPTH24_ROUNDING.md)
- [FP Export Cache](FP_EXPORT_CACHE.md)
- [Fragment Color Inputs](FRAGMENT_COLOR_INPUTS.md)
- [Metal Depth Readback](METAL_DEPTH_READBACK.md)
- [Shadow Comparison](SHADOW_COMPARISON.md)
- [rsx color feedback](rsx-color-feedback.md)
- [rsx framebuffer srgb](rsx-framebuffer-srgb.md)
- [rsx texture gamma](rsx-texture-gamma.md)
- [RSX FIFO notes](rsxfifo.txt)
- [RSX FIFO commands reference (PDF)](RSXFIFOCommands%20-%20PS3%20Developer%20wiki.pdf)

## Persona 5 / XRD664 performance

- [XRD664 Build Profile](XRD664_BUILD_PROFILE.md)
- [XRD664 Frame Latency](XRD664_FRAME_LATENCY.md)
- [XRD664 Critical PATH](XRD664_CRITICAL_PATH.md)
- [XRD664 Aggressive Optimization](XRD664_AGGRESSIVE_OPTIMIZATION.md)
- [XRD664 DMA AND Compiler Experiments](XRD664_DMA_AND_COMPILER_EXPERIMENTS.md)
- [XRD664 PPU SPU RSX Event Optimization](XRD664_PPU_SPU_RSX_EVENT_OPTIMIZATION.md)
- [XRD664 Followup HOT Paths](XRD664_FOLLOWUP_HOT_PATHS.md)
- [XRD664 next hot paths — round 2](XRD664_NEXT_HOTPATHS_ROUND2.md)
- [XRD664 next hot paths — round 3](XRD664_NEXT_HOTPATHS_ROUND3.md)
- [XRD664 next hot paths — round 4](XRD664_NEXT_HOTPATHS_ROUND4.md)
- [JQ Speed Experiments](JQ_SPEED_EXPERIMENTS.md)
- [P5 Release SPU Kernels](P5_RELEASE_SPU_KERNELS.md)

## Diagnostics, verification and provenance

- [Diagnostics](DIAGNOSTICS.md)
- [Debug Console](DEBUG_CONSOLE.md)
- [Regression GATE](REGRESSION_GATE.md)
- [cross platform candidates](cross-platform-candidates.md)
- [metal window close](metal-window-close.md)
- [Rpcs3 Implementation Comparison](RPCS3_IMPLEMENTATION_COMPARISON.md)
- [Rpcs3 License Audit](RPCS3_LICENSE_AUDIT.md)
- [Unimplemented Audit](UNIMPLEMENTED_AUDIT.md)
