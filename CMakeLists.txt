cmake_minimum_required(VERSION 3.20)
# Keep in step with the changelog in README.md. This sat at 0.3.0 until August
# 2026 while the project shipped 0.6.x through 0.8.0, so every build printed
# "ps3recomp runtime v0.3.0" and was believed. v0.9.0 is the first TAGGED one.
project(ps3recomp_runtime
    VERSION 0.20.0
    LANGUAGES C CXX
    DESCRIPTION "ps3recomp - Static recompilation runtime for PS3 games"
)

# ---------------------------------------------------------------------------
# Standards
# ---------------------------------------------------------------------------
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(PS3RECOMP_BUILD_TESTS "Build unit tests" OFF)
option(PS3RECOMP_SPU_NATIVE_CAPTURE "Compile bounded SPU replay capture hooks" OFF)
option(PS3RECOMP_XRD_NATIVE_JOBS "Compile experimental staged native XRD job implementations" OFF)
option(PS3RECOMP_XRD_LIVE_JOBS "Compile experimental captured XRD graphics workload integration" OFF)
if(PS3RECOMP_XRD_LIVE_JOBS AND NOT PS3RECOMP_XRD_NATIVE_JOBS)
    message(FATAL_ERROR "PS3RECOMP_XRD_LIVE_JOBS requires PS3RECOMP_XRD_NATIVE_JOBS")
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/PS3RecompOptimization.cmake")
ps3recomp_resolve_runtime_optimizations()

# cellFiber switches host contexts with Windows fibers on Windows and the
# ucontext routines everywhere else. Apple arm64 has a third, opt-in option: a
# hand-written register switch that skips swapcontext's signal-mask work, and
# unlike ucontext it exists in every Apple process. It is Apple arm64 only
# because host_fiber_aarch64.S implements exactly that ABI.
set(_ps3_fiber_arm64 OFF)
if(APPLE AND (CMAKE_OSX_ARCHITECTURES STREQUAL "arm64" OR
   (NOT CMAKE_OSX_ARCHITECTURES AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")))
    set(_ps3_fiber_arm64 ON)
endif()
set(PS3RECOMP_FIBER_BACKEND "ucontext" CACHE STRING
    "cellFiber host context switch: ucontext (default) or aarch64 (Apple arm64)")
set_property(CACHE PS3RECOMP_FIBER_BACKEND PROPERTY STRINGS ucontext aarch64)
if(PS3RECOMP_FIBER_BACKEND STREQUAL "aarch64")
    if(NOT _ps3_fiber_arm64)
        message(FATAL_ERROR
            "PS3RECOMP_FIBER_BACKEND=aarch64 requires a single-arch Apple arm64 build "
            "(-DCMAKE_OSX_ARCHITECTURES=arm64): host_fiber_aarch64.S is that ABI only, "
            "and a universal binary would need a second one.")
    endif()
    enable_language(ASM)
elseif(NOT PS3RECOMP_FIBER_BACKEND STREQUAL "ucontext")
    message(FATAL_ERROR "Unknown PS3RECOMP_FIBER_BACKEND: ${PS3RECOMP_FIBER_BACKEND} "
        "(expected ucontext or aarch64)")
endif()

# ---------------------------------------------------------------------------
# Collect source files
# ---------------------------------------------------------------------------

# HLE library sources
file(GLOB_RECURSE HLE_SOURCES
    "libs/system/*.c"
    "libs/filesystem/*.c"
    "libs/input/*.c"
    "libs/audio/*.c"
    "libs/video/*.c"
    "libs/network/*.c"
    "libs/spurs/*.c"
    "libs/sync/*.c"
    "libs/codec/*.c"
    "libs/font/*.c"
    "libs/misc/*.c"
    "libs/hardware/*.c"
    "runtime/diag/*.c"      # yz_frontier_trace, used by the live draw engine
)
# Exclude test harnesses (e.g. libs/video/tests/*): they define their own main().
list(FILTER HLE_SOURCES EXCLUDE REGEX "/tests/")

# The AArch64 switch is two files that only make sense together: the assembly
# implements the ABI, the C file maps stacks and states onto it.
if(PS3RECOMP_FIBER_BACKEND STREQUAL "aarch64")
    list(APPEND HLE_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime/platform/host_fiber_aarch64.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime/platform/host_fiber_aarch64.S")
endif()

# The Vulkan RSX backend is opt-in while it grows (stage V0: clear + present).
# It loads libvulkan at run time, so building needs only the Vulkan headers --
# no target-architecture libvulkan, which keeps cross-compiling simple.
option(PS3RECOMP_RSX_VULKAN "Build the Vulkan RSX backend (Linux; opt-in on Windows)" OFF)
list(FILTER HLE_SOURCES EXCLUDE REGEX "rsx_vulkan_backend\\.c$")
if(PS3RECOMP_RSX_VULKAN)
    # Windows: a Win32 window and vulkan-1.dll loaded at run time. The D3D12
    # backend is still built and stays the Windows default; a port selects
    # Vulkan by calling rsx_vulkan_backend_init.
    if(APPLE)
        message(FATAL_ERROR "PS3RECOMP_RSX_VULKAN is not available on macOS")
    endif()
    # VULKAN_SDK: the LunarG SDK on Windows sets it (Include/vulkan/vulkan.h).
    find_path(PS3RECOMP_VULKAN_INCLUDE_DIR vulkan/vulkan.h
        HINTS "$ENV{VULKAN_SDK}/Include" "$ENV{VULKAN_SDK}/include")
    if(NOT PS3RECOMP_VULKAN_INCLUDE_DIR)
        message(FATAL_ERROR "Vulkan headers not found. Debian/Ubuntu: "
            "libvulkan-dev, Fedora: vulkan-headers -- or pass "
            "-DPS3RECOMP_VULKAN_INCLUDE_DIR=<dir containing vulkan/vulkan.h>")
    endif()
    list(APPEND HLE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/rsx_vulkan_backend.c")
    # HLSL -> SPIR-V for guest programs: a stub unless glslang is found below.
    list(APPEND HLE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/rsx_shader_spirv.cpp")
endif()

# The Metal backend is Objective-C and Apple-only, so it is added explicitly
# rather than globbed. It needs no platform #ifdef of its own as a result.
if(APPLE)
    enable_language(OBJC)
    list(APPEND HLE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/rsx_metal_backend.m")
endif()
# The HLSL -> MSL translator is C++ (it drives glslang's C++ API) and compiles
# to a stub wherever the shader tools are absent, so it is part of the
# library everywhere. See the "Guest shaders on Metal" section below.
list(APPEND HLE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/rsx_shader_msl.cpp")
# cellAtrac decodes with FFmpeg's ATRAC3plus decoder as extracted by PPSSPP
# (LGPL-2.1, kept separate in third_party/at3_standalone -- see its README).
# PS3RECOMP_ATRAC_LGPL=OFF swaps the decoder for a stub that fails every open, which keeps the library and any
# binary linked from it free of LGPL code (third_party/at3_stub); the title then sees an ATRAC error.
option(PS3RECOMP_ATRAC_LGPL "Link the LGPL-2.1 ATRAC3plus decoder (cellAtrac)" ON)
if(PS3RECOMP_ATRAC_LGPL)
    file(GLOB AT3_SOURCES "third_party/at3_standalone/*.cpp")
    set_source_files_properties(${AT3_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")  # upstream code
    list(APPEND HLE_SOURCES ${AT3_SOURCES})
else()
    list(APPEND HLE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/at3_stub/at3_stub.c")
endif()

# Runtime core (syscalls, PPU, SPU, memory)
file(GLOB_RECURSE RUNTIME_SOURCES CONFIGURE_DEPENDS
    "runtime/*.c"
    "runtime/*.cpp"
)
# Exclude:
#  - test harnesses (runtime/*/tests/*): they have their own main() and #include
#    per-game generated headers (spu_recomp.h) that a plain library build lacks.
#  - the PPU boot scaffold (runtime/ppu/, runtime/host/): these are compiled
#    per-game against the lifter-generated ppu_recomp.h (and the game's RSX/D3D12
#    backend), not as part of the game-agnostic runtime library. See
#    docs/PPU_RECOMP.md.
#  - spu_dispatch_mt.c: the musttail SPU indirect-branch fast path. It uses
#    __attribute__((musttail)), which MSVC cannot parse, and it must be compiled
#    *inside the game build* by clang so the tail call is guaranteed -- a plain
#    call leaks one resolver frame per guest loop iteration. A port adds it to
#    its own target; see templates/project/CMakeLists.txt.
list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "/tests/|/runtime/ppu/|/runtime/host/|/spu_dispatch_mt\.c$")
# Selected as a pair with its assembly above, never globbed: the .c alone has
# no ps3_host_ctx_switch to link against.
list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "/host_fiber_aarch64\\.c$")

# ---------------------------------------------------------------------------
# Static library
# ---------------------------------------------------------------------------
add_library(ps3recomp_runtime STATIC
    ${HLE_SOURCES}
    ${RUNTIME_SOURCES}
)
if(PS3RECOMP_SPU_NATIVE_CAPTURE)
    target_compile_definitions(ps3recomp_runtime PUBLIC PS3RECOMP_SPU_NATIVE_CAPTURE=1)
endif()
if(PS3RECOMP_XRD_NATIVE_JOBS)
    target_compile_definitions(ps3recomp_runtime PUBLIC PS3RECOMP_XRD_NATIVE_JOBS=1)
endif()
if(PS3RECOMP_XRD_LIVE_JOBS)
    target_compile_definitions(ps3recomp_runtime PUBLIC PS3RECOMP_XRD_LIVE_JOBS=1)
endif()
# Share the existing opt-in profile with generated PPU/SPU code and runtime.
if(PS3RECOMP_OPTIMIZE)
    target_compile_definitions(ps3recomp_runtime PUBLIC PS3RECOMP_OPTIMIZE=1)
endif()
if(PS3RECOMP_XRD_OPTIMIZE)
    target_compile_definitions(ps3recomp_runtime PUBLIC PS3RECOMP_XRD_OPTIMIZE=1)
endif()
target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_D3D12_FRAME_COUNT=${PS3RECOMP_D3D12_FRAME_COUNT})
if(PS3RECOMP_XRD664_WIDE_VMX)
    target_compile_definitions(ps3recomp_runtime PUBLIC PPU_VMX_WIDE_PACK=1 PPU_VMX_WIDE_FP=1)
endif()
ps3recomp_xrd_spu_compile_definitions(_ps3_xrd_spu_definitions)
if(_ps3_xrd_spu_definitions)
    target_compile_definitions(ps3recomp_runtime PUBLIC ${_ps3_xrd_spu_definitions})
endif()
unset(_ps3_xrd_spu_definitions)
if(WIN32 AND PS3RECOMP_XRD664_LOCK_SHARDS)
    target_compile_definitions(ps3recomp_runtime PUBLIC PS3RECOMP_XRD664_LOCK_SHARDS=1)
endif()
if(PS3RECOMP_SPU_DRAIN_FAST_RETURN)
    # The opt-in generated leaf helper is header-inline in lifted TUs.
    target_compile_definitions(ps3recomp_runtime PUBLIC PS3RECOMP_SPU_DRAIN_FAST_RETURN=1)
endif()
if(PS3RECOMP_SPU_LOCKLINE_DEFER_CLOCK)
    target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_SPU_LOCKLINE_DEFER_CLOCK=1)
endif()
if(PS3RECOMP_SPU_LOCKLINE_SRW)
    if(NOT WIN32)
        message(FATAL_ERROR "PS3RECOMP_SPU_LOCKLINE_SRW requires Windows")
    endif()
    target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_SPU_LOCKLINE_SRW=1)
endif()
if(PS3RECOMP_SPU_LOOKUP_CACHE_HASH_MIX)
    target_compile_definitions(ps3recomp_runtime PRIVATE
        PS3RECOMP_SPU_LOOKUP_CACHE_HASH_MIX=1)
endif()
target_compile_definitions(ps3recomp_runtime PRIVATE
    PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE=$<BOOL:${PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE}>)
# cellFiber picks its host context path on this; nothing else reads it.
if(PS3RECOMP_FIBER_BACKEND STREQUAL "aarch64")
    target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_FIBER_HOST_AARCH64=1)
endif()

target_include_directories(ps3recomp_runtime PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

# VMX helpers are inline in the generated PPU code and runtime consumers.
if(PS3RECOMP_PPU_VMX_SSE2)
    target_compile_definitions(ps3recomp_runtime PUBLIC PPU_VMX_ENABLE_SSE2=1)
endif()
if(PS3RECOMP_PPU_VMX_NATIVE_PERMUTE)
    target_compile_definitions(ps3recomp_runtime PUBLIC PPU_VMX_ENABLE_NATIVE_PERMUTE=1)
endif()

# Compile the optional D3D12 GPU-upload feature when the SDK exposes the
# official typed interface. No new SDK requirement; activation is runtime
# opt-in even on recent headers.
if(WIN32 AND PS3RECOMP_D3D12_GPU_UPLOAD)
    include(CheckCSourceCompiles)
    check_c_source_compiles("
        #include <windows.h>
        #include <d3d12.h>
        int main(void) {
            D3D12_FEATURE_DATA_D3D12_OPTIONS16 o = {0};
            D3D12_FEATURE f = D3D12_FEATURE_D3D12_OPTIONS16;
            D3D12_HEAP_TYPE t = D3D12_HEAP_TYPE_GPU_UPLOAD;
            return (int)o.GPUUploadHeapSupported + (int)f + (int)t;
        }" PS3RECOMP_HAS_D3D12_GPU_UPLOAD_SDK)
    if(PS3RECOMP_HAS_D3D12_GPU_UPLOAD_SDK)
        target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_D3D12_GPU_UPLOAD=1)
    endif()
endif()

# HLE modules include their own headers
target_include_directories(ps3recomp_runtime PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/system"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/filesystem"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/input"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/audio"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/network"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/spurs"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/sync"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/codec"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/font"
    "${CMAKE_CURRENT_SOURCE_DIR}/libs/misc"
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/spu"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

if(PS3RECOMP_AUDIO_SSE2_MIX)
    target_compile_definitions(ps3recomp_runtime PRIVATE AUDIO_ENABLE_SSE2_MIX=1)
endif()

# Platform-specific link libraries
if(WIN32)
    # spu_channels uses the Windows address-wait APIs; their import library is
    # Synchronization.lib, which is separate from Kernel32.lib in the Windows SDK.
    target_link_libraries(ps3recomp_runtime PUBLIC synchronization)

    # SDL GameController adds native support for DualSense and other HID pads.
    # Keep XInput as the no-extra-dependency fallback for Xbox controllers.
    find_package(SDL2 QUIET)
    if(SDL2_FOUND)
        if(TARGET SDL2::SDL2-static)
            set(PS3RECOMP_SDL2_TARGET SDL2::SDL2-static)
        elseif(TARGET SDL2::SDL2)
            set(PS3RECOMP_SDL2_TARGET SDL2::SDL2)
        endif()

        if(PS3RECOMP_SDL2_TARGET)
            target_link_libraries(ps3recomp_runtime PRIVATE ${PS3RECOMP_SDL2_TARGET})
            get_target_property(_ps3recomp_sdl2_type ${PS3RECOMP_SDL2_TARGET} TYPE)
            if(_ps3recomp_sdl2_type STREQUAL "SHARED_LIBRARY")
                get_target_property(_ps3recomp_sdl2_runtime
                    ${PS3RECOMP_SDL2_TARGET} IMPORTED_LOCATION)
                set_property(GLOBAL PROPERTY PS3RECOMP_SDL2_RUNTIME
                    "${_ps3recomp_sdl2_runtime}")
            endif()
        else()
            target_include_directories(ps3recomp_runtime PRIVATE ${SDL2_INCLUDE_DIRS})
            target_link_libraries(ps3recomp_runtime PRIVATE ${SDL2_LIBRARIES})
        endif()
        target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_PAD_USE_SDL2=1)
        message(STATUS "  SDL2:         found (Xbox and DualSense GameController input enabled)")
    else()
        message(STATUS "  SDL2:         not found (using XInput; install SDL2 for direct DualSense input)")
    endif()

    target_link_libraries(ps3recomp_runtime PRIVATE
        ws2_32      # Winsock for network modules
        ole32       # COM for WASAPI audio
        bcrypt      # BCryptGenRandom for SSL RNG
        dxguid      # IID_IDXGIFactory6 used by the D3D12 backend
    )
else()
    # cellPad and cellAudio select their SDL2 backends unconditionally off
    # Windows (see PAD_BACKEND_SDL2 / AUDIO_BACKEND_SDL2), so SDL2 is required
    # here -- docs/BUILDING.md already lists it as the Linux/macOS dependency.
    find_package(SDL2 QUIET)
    if(SDL2_FOUND)
        if(TARGET SDL2::SDL2)
            target_link_libraries(ps3recomp_runtime PRIVATE SDL2::SDL2)
        else()
            target_include_directories(ps3recomp_runtime PRIVATE ${SDL2_INCLUDE_DIRS})
            target_link_libraries(ps3recomp_runtime PRIVATE ${SDL2_LIBRARIES})
        endif()
        message(STATUS "  SDL2:         found (input + audio backends enabled)")
    else()
        message(FATAL_ERROR
            "SDL2 not found. It provides the cellPad and cellAudio backends on "
            "non-Windows hosts.\n"
            "  macOS:  brew install sdl2\n"
            "  Debian: apt install libsdl2-dev\n"
            "If SDL2 is installed in a non-standard prefix, pass "
            "-DCMAKE_PREFIX_PATH=<prefix>.")
    endif()

    find_package(Threads REQUIRED)
    target_link_libraries(ps3recomp_runtime PRIVATE Threads::Threads)
endif()

if(APPLE)
    target_link_libraries(ps3recomp_runtime PUBLIC
        "-framework Metal"
        "-framework QuartzCore"
        "-framework Foundation"
        "-framework AppKit"
        "-framework ApplicationServices"
    )
    set_source_files_properties(
        "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/rsx_metal_backend.m"
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    message(STATUS "  Metal:        RSX backend enabled (rsx_metal_backend.m)")
endif()

if(PS3RECOMP_RSX_VULKAN)
    target_include_directories(ps3recomp_runtime PRIVATE "${PS3RECOMP_VULKAN_INCLUDE_DIR}")
    # PUBLIC: ps3recomp_host selects its backend on this definition.
    target_compile_definitions(ps3recomp_runtime PUBLIC PS3RECOMP_RSX_VULKAN)
    target_link_libraries(ps3recomp_runtime PUBLIC ${CMAKE_DL_LIBS})
    message(STATUS "  Vulkan:       RSX backend enabled (rsx_vulkan_backend.c, headers in ${PS3RECOMP_VULKAN_INCLUDE_DIR})")
endif()

# cellVdec decodes H.264 / MPEG-2 through FFmpeg when this is on. libavcodec
# is loaded at run time (dlopen / LoadLibrary), never linked, so building needs
# only the FFmpeg headers, and a binary run where FFmpeg is absent -- or with
# PS3RECOMP_FFMPEG=0 -- keeps the callback-only decoders. FFmpeg stays a
# separate, user-supplied LGPL library. See libs/codec/ffmpeg_runtime.h.
option(PS3RECOMP_FFMPEG_RUNTIME "Decode media through FFmpeg loaded at run time (needs the FFmpeg headers)" OFF)
if(PS3RECOMP_FFMPEG_RUNTIME)
    find_path(PS3RECOMP_FFMPEG_INCLUDE_DIR libavcodec/avcodec.h)
    if(NOT PS3RECOMP_FFMPEG_INCLUDE_DIR)
        message(FATAL_ERROR "FFmpeg headers not found. Debian/Ubuntu: "
            "libavcodec-dev, Fedora: ffmpeg-free-devel, MSYS2: mingw-w64-x86_64-ffmpeg "
            "-- or pass -DPS3RECOMP_FFMPEG_INCLUDE_DIR=<dir containing libavcodec/avcodec.h>")
    endif()
    target_include_directories(ps3recomp_runtime PRIVATE "${PS3RECOMP_FFMPEG_INCLUDE_DIR}")
    target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_FFMPEG_RUNTIME)
    target_link_libraries(ps3recomp_runtime PUBLIC ${CMAKE_DL_LIBS})
    message(STATUS "  FFmpeg:       run-time loaded (headers in ${PS3RECOMP_FFMPEG_INCLUDE_DIR})")
endif()

# Native on-screen keyboard hosts for cellOskDialog (libs/misc/osk_native.h).
# All are off by default; without one the legacy cellOskDialog stub is used.
if(NOT WIN32 AND NOT APPLE)
    # No toolkit dialog: a dialog opens with its initial text and is confirmed
    # only through OSK_NATIVE_CONTROL_FILE (libs/misc/osk_headless.c).
    option(PS3RECOMP_NATIVE_OSK_HEADLESS "Build the headless native OSK host (mailbox-confirmed)" OFF)
    if(PS3RECOMP_NATIVE_OSK_HEADLESS)
        target_compile_definitions(ps3recomp_runtime PRIVATE PS3RECOMP_NATIVE_OSK_HEADLESS=1)
        message(STATUS "  OSK:          headless native host")
    endif()
endif()

# ---------------------------------------------------------------------------
# Guest shaders on Metal: HLSL -> SPIR-V -> MSL
# ---------------------------------------------------------------------------
# The RSX decompilers emit HLSL for the D3D12 backend. Metal cannot compile
# that, so libs/video/rsx_shader_msl.cpp lowers it with glslang (HLSL ->
# SPIR-V) and spirv-cross (SPIR-V -> MSL). Both are optional: without them the
# module compiles to a stub, rsx_hlsl_to_msl_available() says so, and the
# Metal backend stays on its fixed-function path. The translation has no GPU
# in it, so it is built and tested on Linux as well -- that is where the
# decompilers' HLSL meets glslang's front end on every push.
#
#   macOS:  brew install glslang spirv-cross
#   Debian: apt install glslang-dev glslang-tools spirv-tools \
#                       libspirv-cross-c-shared-dev
#           (glslang-tools only because the packaged CMake config declares
#           the standalone binary as an imported target and fails to load
#           without it)
set(PS3RECOMP_MSL_TRANSLATION OFF)
if(UNIX)
    find_package(glslang CONFIG QUIET)

    # spirv-cross's C API. Debian ships it as a shared library and Homebrew as
    # a static one, under different pkg-config names -- and pkg-config itself
    # is not a given on a Mac, so fall back to a plain header + library search.
    set(SPVC_OK OFF)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SPVC QUIET spirv-cross-c-shared)
        if(NOT SPVC_FOUND)
            pkg_check_modules(SPVC QUIET spirv-cross-c)
        endif()
        if(SPVC_FOUND)
            set(SPVC_INC     ${SPVC_INCLUDE_DIRS})
            set(SPVC_LIBS    ${SPVC_LINK_LIBRARIES})
            set(SPVC_LIBDIRS ${SPVC_LIBRARY_DIRS})
            set(SPVC_OK ON)
        endif()
    endif()
    if(NOT SPVC_OK)
        find_path(SPVC_INC_DIR spirv_cross_c.h PATH_SUFFIXES spirv_cross)
        find_library(SPVC_LIB NAMES spirv-cross-c-shared spirv-cross-c)
        if(SPVC_INC_DIR AND SPVC_LIB)
            set(SPVC_INC  ${SPVC_INC_DIR})
            set(SPVC_LIBS ${SPVC_LIB})
            get_filename_component(SPVC_LIBDIRS "${SPVC_LIB}" DIRECTORY)
            set(SPVC_OK ON)
        endif()
    endif()

    if(glslang_FOUND AND SPVC_OK
       AND TARGET glslang::glslang AND TARGET glslang::SPIRV)
        add_library(ps3recomp_msl_translation INTERFACE)
        target_compile_definitions(ps3recomp_msl_translation INTERFACE
            PS3RECOMP_HAVE_MSL_TRANSLATION=1)
        target_include_directories(ps3recomp_msl_translation INTERFACE ${SPVC_INC})
        target_link_libraries(ps3recomp_msl_translation INTERFACE
            glslang::glslang glslang::SPIRV ${SPVC_LIBS})
        if(TARGET glslang::glslang-default-resource-limits)
            target_link_libraries(ps3recomp_msl_translation INTERFACE
                glslang::glslang-default-resource-limits)
        endif()
        # A static spirv-cross C API (Homebrew's) needs the backends it was
        # built from, and neither pkg-config nor the library name says so:
        # pick up the static siblings next to it. The shared one carries
        # its own.
        if(SPVC_LIBS MATCHES "\\.a$")
            foreach(part msl glsl hlsl cpp reflect util core)
                find_library(SPVC_PART_${part} NAMES spirv-cross-${part}
                    HINTS ${SPVC_LIBDIRS} NO_DEFAULT_PATH)
                if(SPVC_PART_${part})
                    target_link_libraries(ps3recomp_msl_translation INTERFACE
                        ${SPVC_PART_${part}})
                endif()
            endforeach()
        endif()
        # The translator's identity in the MSL translation cache: a hash of its
        # sources, so a rebuild that changes nothing keeps the cached files and
        # an edit to the translator retires them. (Its build time did the
        # latter too, and threw the whole cache away on every rebuild.)
        set(_msl_sources libs/video/rsx_shader_msl.cpp libs/video/rsx_shader_msl.h)
        set(_msl_text "")
        foreach(f IN LISTS _msl_sources)
            file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/${f}" _h)
            string(APPEND _msl_text "${_h}")
        endforeach()
        string(SHA256 _msl_id "${_msl_text}")
        string(SUBSTRING "${_msl_id}" 0 23 _msl_id)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_msl_sources})
        target_compile_definitions(ps3recomp_msl_translation INTERFACE
            "PS3RECOMP_MSL_TRANSLATOR_ID=\"${_msl_id}\"")
        target_link_libraries(ps3recomp_runtime PRIVATE ps3recomp_msl_translation)
        set(PS3RECOMP_MSL_TRANSLATION ON)
        message(STATUS "  Shaders:      guest programs translated to MSL (glslang ${glslang_VERSION}, ${SPVC_LIBS})")
    else()
        message(STATUS "  Shaders:      glslang/spirv-cross not found; Metal backend stays fixed-function")
    endif()
endif()

# Guest shaders on Vulkan: HLSL -> SPIR-V. glslang only -- Vulkan consumes
# SPIR-V, so spirv-cross is not needed. Without glslang
# libs/video/rsx_shader_spirv.cpp is a stub and the Vulkan backend stays on
# its fixed-function path.
if(PS3RECOMP_RSX_VULKAN)
    # The lookup above is POSIX-only (it also serves the Metal translation);
    # the opt-in Windows Vulkan backend looks glslang up on its own.
    if(WIN32 AND NOT glslang_FOUND)
        find_package(glslang CONFIG QUIET)
    endif()
    if(glslang_FOUND AND TARGET glslang::glslang AND TARGET glslang::SPIRV)
        set_source_files_properties(
            "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/rsx_shader_spirv.cpp"
            PROPERTIES COMPILE_DEFINITIONS PS3RECOMP_HAVE_SPIRV_TRANSLATION=1)
        target_link_libraries(ps3recomp_runtime PRIVATE glslang::glslang glslang::SPIRV)
        if(TARGET glslang::glslang-default-resource-limits)
            target_link_libraries(ps3recomp_runtime PRIVATE
                glslang::glslang-default-resource-limits)
        endif()
        set(PS3RECOMP_SPIRV_TRANSLATION ON)
        message(STATUS "  Vulkan:       guest programs available (glslang ${glslang_VERSION}); "
                       "opt in with PS3RECOMP_VK_GUEST_PROGRAMS=1")
    else()
        message(STATUS "  Vulkan:       glslang not found; guest programs unavailable")
    endif()
endif()

# ---------------------------------------------------------------------------
# Compiler flags
# ---------------------------------------------------------------------------
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(ps3recomp_runtime PRIVATE
        -Wall -Wextra -Wno-unused-parameter
        -fno-strict-aliasing
        # No spontaneous fused multiply-add. MSVC never contracts, and x86-64
        # without -mfma has nothing to contract into, so every validated
        # result came from separate multiplies and adds; arm64 has FMA in
        # the base ISA and Clang fuses by default there. A PPC fmadd is
        # spelt as one where the lifter means one.
        -ffp-contract=off
        # Explicit, because the per-config defaults cannot be trusted: this
        # tree's caches carry CMAKE_C_FLAGS_RELEASE="" and CMAKE_CXX_FLAGS_RELEASE="",
        # and clang-cl with no /O flag compiles at /Od -- a "Release" runtime
        # was unoptimised without a word. Duplicating a default -O2 is harmless.
        # Every configuration but Debug, including none: a port configured
        # without CMAKE_BUILD_TYPE matched neither name and compiled the whole
        # runtime -- the FIFO walker, the draw engine, the MFC -- at -O0.
        $<$<NOT:$<CONFIG:Debug>>:-O2>
    )
    # SSE4.1 (any x86-64 since ~2008): pshufb/blendv for spu_shufb, the
    # hottest SPU op in lifted audio code. Probed rather than assumed: recent
    # Apple clang rejects the flag outright for arm64 ("unsupported option
    # '-msse4.1'"), which stops the whole runtime from building there.
    include(CheckCCompilerFlag)
    check_c_compiler_flag(-msse4.1 PS3RECOMP_HAS_MSSE41)
    if(PS3RECOMP_HAS_MSSE41)
        # Lifted consumers compile the same static-inline SPU helpers. Export
        # the runtime's existing ISA requirement so their fast path agrees.
        target_compile_options(ps3recomp_runtime PUBLIC -msse4.1)
    endif()
elseif(MSVC)
    # Real cl.exe -- clang-cl reports its id as Clang and is handled above.
    #
    # This does not currently build. The runtime and the lifted output use GCC/
    # Clang builtins that cl has no equivalent for, and the failure lands as a
    # wall of errors in whichever file the build happens to reach first rather
    # than as anything that names the cause. Say it here instead.
    message(WARNING
        "Building with cl.exe (MSVC). This is not currently supported.\n"
        "  The runtime uses __atomic_* builtins, __int128 and __builtin_bswap*, "
        "and the lifted output uses __int128 for the PPC 64x64 multiplies. "
        "cl has none of them.\n"
        "  Use clang-cl instead -- it consumes the MSVC headers and libraries, "
        "so nothing else about a Visual Studio build changes:\n"
        "    cmake -S . -B build -G Ninja "
        "-DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl\n"
        "  See docs/BUILDING.md. Porting the intrinsics to cl is a welcome "
        "contribution; nothing else stands in the way.")
    target_compile_options(ps3recomp_runtime PRIVATE
        /W3 /wd4100 /wd4244 /wd4267 /wd4996
        /Zc:__cplusplus
        /experimental:c11atomics   # Enable C11 <stdatomic.h> support
    )
    target_compile_definitions(ps3recomp_runtime PRIVATE
        _CRT_SECURE_NO_WARNINGS
    )
endif()

if(NOT MSVC AND NOT WIN32)
    # dladdr/Dl_info (runtime/platform/win32_backtrace.h) are GNU extensions
    # that glibc hides unless _GNU_SOURCE is set. g++ defines it implicitly,
    # so the C++ boot scaffold never noticed; a C file including the same
    # shim does not get it for free.
    target_compile_definitions(ps3recomp_runtime PRIVATE _GNU_SOURCE)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(PS3RECOMP_BUILD_TESTS)
    include(CTest)
    foreach(_mode 0 1)
        add_executable(test_xrd_lane_profile_${_mode} tests/test_xrd_lane_profile.c)
        target_compile_definitions(test_xrd_lane_profile_${_mode} PRIVATE PS3RECOMP_XRD_OPTIMIZE=${_mode})
        add_test(NAME xrd_lane_profile_${_mode} COMMAND test_xrd_lane_profile_${_mode})
    endforeach()
    add_executable(test_p5_host_optimization_defaults
        tests/test_p5_host_optimization_defaults.cpp)
    target_compile_definitions(test_p5_host_optimization_defaults PRIVATE
        PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS=1)
    add_test(NAME p5_host_optimization_defaults COMMAND test_p5_host_optimization_defaults)
    add_executable(test_p5_host_optimization_defaults_disabled
        tests/test_p5_host_optimization_defaults.cpp)
    add_test(NAME p5_host_optimization_defaults_disabled
        COMMAND test_p5_host_optimization_defaults_disabled)
    add_executable(test_spu_masked_hash runtime/spu/tests/test_spu_masked_hash.c)
    add_test(NAME spu_masked_hash COMMAND test_spu_masked_hash)
    add_executable(test_spu_job_plan_cache runtime/spu/tests/test_spu_job_plan_cache.c)
    add_test(NAME spu_job_plan_cache COMMAND test_spu_job_plan_cache)
    add_executable(test_spu_job_reset_match tests/test_spu_job_reset_match.c)
    if(PS3RECOMP_XRD664_RESET_SIMD_MATCH)
        target_compile_definitions(test_spu_job_reset_match PRIVATE SPU_JOB_RESET_SIMD_MATCH=1)
    endif()
    add_test(NAME spu_job_reset_match COMMAND test_spu_job_reset_match)
    set_tests_properties(spu_job_reset_match PROPERTIES TIMEOUT 120)
    add_executable(test_spu_stage_cached_view tests/test_spu_stage_cached_view.c)
    add_test(NAME spu_stage_cached_view COMMAND test_spu_stage_cached_view)
    add_executable(test_spu_stage_snapshot tests/test_spu_stage_snapshot.c)
    add_test(NAME spu_stage_snapshot COMMAND test_spu_stage_snapshot)
    add_executable(test_spu_dma_list_runs tests/test_spu_dma_list_runs.c)
    add_executable(test_spu_dma_list_limits tests/test_spu_dma_list_limits.c)
    add_test(NAME spu_dma_list_runs COMMAND test_spu_dma_list_runs)
    add_test(NAME spu_dma_list_limits COMMAND test_spu_dma_list_limits)
    set_tests_properties(spu_dma_list_runs spu_dma_list_limits PROPERTIES TIMEOUT 60)
    add_executable(test_spu_job_header tests/test_spu_job_header.c)
    add_test(NAME spu_job_header COMMAND test_spu_job_header)
    add_executable(test_spu_job_watch_clear tests/test_spu_job_watch_clear.c)
    add_test(NAME spu_job_watch_clear COMMAND test_spu_job_watch_clear)
    if(WIN32)
        add_executable(test_job_context_watch_prefix runtime/spu/tests/test_job_context_watch_prefix.c)
        if(MSVC)
            target_compile_options(test_job_context_watch_prefix PRIVATE /UNDEBUG)
        else()
            target_compile_options(test_job_context_watch_prefix PRIVATE -UNDEBUG)
        endif()
        add_test(NAME job_context_watch_prefix COMMAND test_job_context_watch_prefix)
        set_tests_properties(job_context_watch_prefix PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    endif()
    add_executable(test_rsx_index_fused tests/test_rsx_index_fused.c)
    add_test(NAME rsx_index_fused COMMAND test_rsx_index_fused)
    add_executable(test_rsx_shader_run
        libs/video/tests/test_rsx_shader_run.c
        libs/video/rsx_vp_upload.c)
    target_include_directories(test_rsx_shader_run PRIVATE include libs/video)
    add_test(NAME rsx_shader_run COMMAND test_rsx_shader_run)
    foreach(_target test_spu_masked_hash test_spu_job_plan_cache test_spu_job_reset_match test_spu_stage_cached_view test_spu_stage_snapshot test_spu_dma_list_runs test_spu_dma_list_limits test_spu_job_header test_spu_job_watch_clear test_rsx_shader_run)
        if(MSVC)
            target_compile_options(${_target} PRIVATE /UNDEBUG)
        else()
            target_compile_options(${_target} PRIVATE -UNDEBUG)
        endif()
    endforeach()
    # An ISA-specific fixture must not silently test the scalar fallback.
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|x64)$"
       AND CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$" AND NOT MSVC)
        add_executable(test_spu_avx2_float_add tests/test_spu_avx2_float_add.c)
        target_compile_options(test_spu_avx2_float_add PRIVATE -mavx2 -UNDEBUG)
        add_test(NAME spu_avx2_float_add COMMAND test_spu_avx2_float_add)
        set_tests_properties(spu_avx2_float_add PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_executable(test_spu_avx2_float_add_wrapper tests/test_spu_avx2_float_add.c)
        target_compile_definitions(test_spu_avx2_float_add_wrapper PRIVATE
            SPU_AVX2_FLOAT_ADD=1 SPU_ADD_PRODUCTION_WRAPPER=1)
        target_include_directories(test_spu_avx2_float_add_wrapper PRIVATE include runtime/spu)
        target_compile_options(test_spu_avx2_float_add_wrapper PRIVATE -mavx2 -UNDEBUG)
        if(NOT WIN32)
            target_link_libraries(test_spu_avx2_float_add_wrapper PRIVATE m)
        endif()
        add_test(NAME spu_avx2_float_add_wrapper COMMAND test_spu_avx2_float_add_wrapper)
        set_tests_properties(spu_avx2_float_add_wrapper PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_executable(test_spu_avx2_estimates tests/test_spu_avx2_estimates.c)
        target_compile_options(test_spu_avx2_estimates PRIVATE -mavx2 -UNDEBUG)
        add_test(NAME spu_avx2_estimates COMMAND test_spu_avx2_estimates)
        set_tests_properties(spu_avx2_estimates PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_executable(test_spu_x86_integer_misc tests/test_spu_x86_integer_misc.c)
        target_compile_options(test_spu_x86_integer_misc PRIVATE -msse4.1 -mno-avx -mno-avx2 -UNDEBUG)
        add_test(NAME spu_x86_integer_misc COMMAND test_spu_x86_integer_misc)
        set_tests_properties(spu_x86_integer_misc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_executable(test_spu_sse_float_compare tests/test_spu_sse_float_compare.c)
        target_compile_options(test_spu_sse_float_compare PRIVATE -msse2 -mno-avx -mno-avx2 -UNDEBUG)
        add_test(NAME spu_sse_float_compare COMMAND test_spu_sse_float_compare)
        add_executable(test_spu_sse_estimates runtime/spu/tests/test_spu_float_est.c)
        target_include_directories(test_spu_sse_estimates PRIVATE include runtime/spu)
        target_compile_definitions(test_spu_sse_estimates PRIVATE
            SPU_SSE_ESTIMATES=1 SPU_REQUIRE_SSE_ESTIMATES=1)
        target_compile_options(test_spu_sse_estimates PRIVATE -msse2 -mno-avx -mno-avx2 -UNDEBUG)
        if(NOT WIN32)
            target_link_libraries(test_spu_sse_estimates PRIVATE m)
        endif()
        add_test(NAME spu_sse_estimates COMMAND test_spu_sse_estimates)
        set_tests_properties(spu_sse_estimates PROPERTIES TIMEOUT 120)
        add_subdirectory(tests/xrd_spu_profile)
    endif()
    add_executable(test_spu_dcache_assoc runtime/spu/tests/test_spu_dcache_assoc.c)
    target_include_directories(test_spu_dcache_assoc PRIVATE runtime/spu)
    if(MSVC)
        target_compile_options(test_spu_dcache_assoc PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_spu_dcache_assoc PRIVATE -UNDEBUG)
    endif()
    add_test(NAME spu_dcache_assoc COMMAND test_spu_dcache_assoc)
    add_executable(test_spu_overlay_lookup_cache runtime/spu/tests/test_spu_overlay_lookup_cache.c)
    target_include_directories(test_spu_overlay_lookup_cache PRIVATE runtime/spu)
    if(MSVC)
        target_compile_options(test_spu_overlay_lookup_cache PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_spu_overlay_lookup_cache PRIVATE -UNDEBUG)
    endif()
    add_test(NAME spu_overlay_lookup_cache COMMAND test_spu_overlay_lookup_cache)
    foreach(_victim_mode IN ITEMS 0 1)
        add_executable(test_spu_lookup_victim_cache_${_victim_mode}
            runtime/spu/tests/test_spu_lookup_victim_cache.c)
        target_include_directories(test_spu_lookup_victim_cache_${_victim_mode} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/spu")
        target_compile_definitions(test_spu_lookup_victim_cache_${_victim_mode} PRIVATE
            PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE=${_victim_mode})
        if(MSVC)
            target_compile_options(test_spu_lookup_victim_cache_${_victim_mode} PRIVATE /UNDEBUG)
        else()
            target_compile_options(test_spu_lookup_victim_cache_${_victim_mode} PRIVATE -UNDEBUG)
        endif()
        add_test(NAME spu_lookup_victim_cache_${_victim_mode}
            COMMAND test_spu_lookup_victim_cache_${_victim_mode})
    endforeach()
    if(WIN32)
        add_executable(test_spu_lockline_srw runtime/spu/tests/test_spu_lockline_srw.c)
        target_include_directories(test_spu_lockline_srw PRIVATE include)
        target_compile_definitions(test_spu_lockline_srw PRIVATE PS3RECOMP_SPU_LOCKLINE_SRW=1)
        add_test(NAME spu_lockline_srw COMMAND test_spu_lockline_srw)
        set_tests_properties(spu_lockline_srw PROPERTIES TIMEOUT 40)

        # Exercise the SPURS job preparation paths in isolated processes so
        # their process-cached opt-in flags cannot leak between fixtures.
        add_executable(test_spurs_jq_copy_async libs/spurs/tests/test_jq_copy_async.c)
        target_include_directories(test_spurs_jq_copy_async PRIVATE
            include libs/spurs runtime/ppu runtime/spu)
        add_test(NAME spurs_jq_copy_async COMMAND test_spurs_jq_copy_async --async)
        add_test(NAME spurs_jq_shared_images COMMAND test_spurs_jq_copy_async --share)
        add_test(NAME spurs_jq_task_recycling COMMAND test_spurs_jq_copy_async --recycle)
        add_test(NAME spurs_jq_sync_copy COMMAND test_spurs_jq_copy_async --sync)
        set_tests_properties(spurs_jq_copy_async spurs_jq_shared_images
            spurs_jq_task_recycling spurs_jq_sync_copy PROPERTIES TIMEOUT 30)
        add_executable(test_spurs_jq_spu0_lease libs/spurs/tests/test_jq_spu0_lease.c)
        target_include_directories(test_spurs_jq_spu0_lease PRIVATE
            include libs/spurs runtime/ppu runtime/spu)
        add_test(NAME spurs_jq_spu0_lease COMMAND test_spurs_jq_spu0_lease)
        set_tests_properties(spurs_jq_spu0_lease PROPERTIES TIMEOUT 30)
    endif()
    # sync_stress is written directly against the Win32 threading API
    # (WaitForMultipleObjects, joinable HANDLEs, Interlocked*, CRITICAL_SECTION).
    # Off Windows all of that comes from runtime/platform/win32_compat.h, so
    # the suite runs everywhere -- and is the arm64 memory-model regression
    # net for the lv2 sync primitives.
    add_subdirectory(tests/sync_stress)
    # cellFiber switches contexts with Windows fibers on Windows and ucontext
    # everywhere else. Apple deprecated the ucontext routines and gates both
    # them and the shape of ucontext_t on _XOPEN_SOURCE, so whether that path
    # works on arm64 is a question to answer rather than assume.
    add_subdirectory(tests/fiber_switch)
    # The AArch64 switch as a standalone unit: a two-sided ABI probe, the
    # guard-page layout, thread pinning and the fail-closed invariants. It
    # compiles the backend itself, so it runs whether or not the runtime
    # selects it -- Apple arm64 is the only host its assembly implements.
    if(_ps3_fiber_arm64)
        add_subdirectory(tests/host_fiber)
    endif()
    # Syscall 14's address/flags classification as a plain unit test: the
    # check is pure, so the test links one runtime translation unit
    # (lv2_lock_line.c) and nothing else.
    add_subdirectory(tests/syscalls)
    # cellVdec through its guest API: the callback-only decoder always, and
    # real H.264 / MPEG-2 decode when FFmpeg is on (libs/codec/tests).
    add_subdirectory(libs/codec/tests)
    # cellGcm's FIFO walker without a backend: where GET_REPORT writes for
    # each report DMA context. Links the runtime like the POSIX host below.
    if(UNIX)
        add_subdirectory(tests/gcm_reports)
        # The per-call tile and zcull log lines, gated on PS3_VERBOSE.
        add_subdirectory(tests/gcm_tile_log)
        # The same walker's JUMP decode: the old and the new form.
        add_subdirectory(tests/gcm_fifo_jump)
    endif()
    # The guest write watch (default off) on synthetic guest memory.
    add_executable(test_vm_write_watch tests/test_vm_write_watch.c runtime/memory/vm_watch.c)
    target_include_directories(test_vm_write_watch PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    if(NOT WIN32)
        target_link_libraries(test_vm_write_watch PRIVATE Threads::Threads)
    endif()
    add_test(NAME vm_write_watch COMMAND test_vm_write_watch)
    add_test(NAME vm_write_watch_off COMMAND test_vm_write_watch off)
    add_test(NAME vm_write_watch_strict COMMAND test_vm_write_watch strict)
    set_tests_properties(vm_write_watch vm_write_watch_off vm_write_watch_strict PROPERTIES TIMEOUT 60)
    set_tests_properties(vm_write_watch_strict PROPERTIES WILL_FAIL TRUE)
    # Preservation sessions (copy on first write) of the write watch.
    add_executable(test_vm_preserve tests/test_vm_preserve.c runtime/memory/vm_watch.c)
    target_include_directories(test_vm_preserve PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    if(NOT WIN32)
        target_link_libraries(test_vm_preserve PRIVATE Threads::Threads)
    endif()
    add_test(NAME vm_preserve COMMAND test_vm_preserve)
    set_tests_properties(vm_preserve PROPERTIES TIMEOUT 60)
    # PS3_LOG_FIRST, the saturating counter behind the "first n times" log lines.
    add_executable(test_log_first tests/test_log_first.c)
    target_include_directories(test_log_first PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    add_test(NAME log_first COMMAND test_log_first)

    if(NOT WIN32)
        # The vector single-precision ops against the exact per-lane references.
        add_executable(test_spu_float_exact
            runtime/spu/tests/test_spu_float_exact.c)
        target_include_directories(test_spu_float_exact PRIVATE include runtime/spu)
        target_compile_options(test_spu_float_exact PRIVATE -UNDEBUG)
        target_link_libraries(test_spu_float_exact PRIVATE m)
        add_test(NAME spu_float_exact COMMAND test_spu_float_exact)
        set_tests_properties(spu_float_exact PROPERTIES TIMEOUT 300)
        # The vector forms against the scalar per-lane forms, directly.
        add_executable(test_spu_float_vector_scalar
            runtime/spu/tests/test_spu_float_vector_scalar.c)
        target_include_directories(test_spu_float_vector_scalar PRIVATE include runtime/spu)
        target_compile_options(test_spu_float_vector_scalar PRIVATE -UNDEBUG)
        target_link_libraries(test_spu_float_vector_scalar PRIVATE m)
        add_test(NAME spu_float_vector_scalar COMMAND test_spu_float_vector_scalar 4)
        set_tests_properties(spu_float_vector_scalar PROPERTIES TIMEOUT 300)
        # On x86 both take the ISA the runtime and lifted code are built for, so the SSE4.1
        # vector form is the one under test; no contraction, as in the runtime.
        if(PS3RECOMP_HAS_MSSE41)
            target_compile_options(test_spu_float_exact PRIVATE -msse4.1 -ffp-contract=off)
            target_compile_options(test_spu_float_vector_scalar PRIVATE -msse4.1 -ffp-contract=off)
        endif()

        # The interpreter's op/immediate decode at the opcode-width and
        # immediate-form boundaries, against ISA-layout encodings.
        add_executable(test_spu_decode
            runtime/spu/tests/test_spu_decode.c)
        target_include_directories(test_spu_decode PRIVATE include runtime/spu)
        target_compile_options(test_spu_decode PRIVATE -UNDEBUG)
        target_link_libraries(test_spu_decode PRIVATE m)
        add_test(NAME spu_decode COMMAND test_spu_decode)
        set_tests_properties(spu_decode PROPERTIES TIMEOUT 30)

        # Numeric edge cases of the conversion, double-extension and estimate
        # helpers (cflts/cfltu, fesd/frds, fi/frest).
        add_executable(test_spu_numeric_semantics
            runtime/spu/tests/test_spu_numeric_semantics.c)
        target_include_directories(test_spu_numeric_semantics PRIVATE include runtime/spu)
        target_compile_options(test_spu_numeric_semantics PRIVATE -UNDEBUG)
        target_link_libraries(test_spu_numeric_semantics PRIVATE m)
        add_test(NAME spu_numeric_semantics COMMAND test_spu_numeric_semantics)
        set_tests_properties(spu_numeric_semantics PROPERTIES TIMEOUT 30)

        # fi and cflts (NEON on ARM64) against their scalar references, in the
        # default FPCR and under round-toward-zero plus flush-to-zero.
        add_executable(test_spu_fi_cflts_neon
            runtime/spu/tests/test_spu_fi_cflts_neon.c)
        target_include_directories(test_spu_fi_cflts_neon PRIVATE include runtime/spu)
        target_compile_options(test_spu_fi_cflts_neon PRIVATE -UNDEBUG)
        target_link_libraries(test_spu_fi_cflts_neon PRIVATE m)
        add_test(NAME spu_fi_cflts_neon COMMAND test_spu_fi_cflts_neon)
        set_tests_properties(spu_fi_cflts_neon PROPERTIES TIMEOUT 300)

        add_executable(test_spu_lockline_wait
            runtime/spu/tests/test_spu_lockline_wait.c)
        target_include_directories(test_spu_lockline_wait PRIVATE include)
        target_compile_options(test_spu_lockline_wait PRIVATE -UNDEBUG)
        target_link_libraries(test_spu_lockline_wait PRIVATE Threads::Threads)
        add_test(NAME spu_lockline_wait COMMAND test_spu_lockline_wait)
        set_tests_properties(spu_lockline_wait PROPERTIES TIMEOUT 15)

    endif()
    add_executable(test_spu_coh_bitmap_range
        runtime/spu/tests/test_spu_coh_bitmap_range.c
        runtime/spu/tests/test_spu_coh_bitmap_concurrent.cpp)
    if(NOT WIN32)
        target_link_libraries(test_spu_coh_bitmap_range PRIVATE Threads::Threads)
    endif()
    if(MSVC)
        target_compile_options(test_spu_coh_bitmap_range PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_spu_coh_bitmap_range PRIVATE -UNDEBUG)
    endif()
    add_test(NAME spu_coh_bitmap_range COMMAND test_spu_coh_bitmap_range)
    set_tests_properties(spu_coh_bitmap_range PROPERTIES TIMEOUT 60)
    add_executable(test_spu_dma_single_put tests/test_spu_dma_single_put.c)
    add_executable(test_spu_coh_leaf_publication tests/test_spu_coh_leaf_publication.cpp)
    if(NOT WIN32)
        target_link_libraries(test_spu_coh_leaf_publication PRIVATE Threads::Threads)
    endif()
    foreach(_target test_spu_dma_single_put test_spu_coh_leaf_publication)
        if(MSVC)
            target_compile_options(${_target} PRIVATE /UNDEBUG)
        else()
            target_compile_options(${_target} PRIVATE -UNDEBUG)
        endif()
    endforeach()
    add_test(NAME spu_dma_single_put COMMAND test_spu_dma_single_put)
    add_test(NAME spu_coh_leaf_publication COMMAND test_spu_coh_leaf_publication)
    set_tests_properties(spu_dma_single_put spu_coh_leaf_publication PROPERTIES TIMEOUT 60)

    # The private SPU job initializer skips clearing LS only when the caller
    # immediately supplies the full image. Compare every context byte against
    # ordinary initialization at the prefix-size boundary cases.
    add_executable(test_spu_context_job_prefix
        runtime/spu/tests/test_spu_context_job_prefix.c)
    target_include_directories(test_spu_context_job_prefix PRIVATE include runtime/spu)
    if(MSVC)
        target_compile_options(test_spu_context_job_prefix PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_spu_context_job_prefix PRIVATE -UNDEBUG)
    endif()
    add_test(NAME spu_context_job_prefix COMMAND test_spu_context_job_prefix)
    set_tests_properties(spu_context_job_prefix PROPERTIES TIMEOUT 30)

    add_executable(test_rsx_present_policy tests/test_rsx_present_policy.c)
    target_include_directories(test_rsx_present_policy PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/libs/video")
    add_test(NAME rsx_present_policy COMMAND test_rsx_present_policy)

    # Exact-byte reuse for the D3D12 vertex-constant snapshot cache. This is
    # a pure host-side test and does not require a GPU or the full backend.
    add_executable(test_constant_snapshot_cache
        libs/video/tests/test_constant_snapshot_cache.c)
    target_include_directories(test_constant_snapshot_cache PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/libs/video")
    if(MSVC)
        target_compile_options(test_constant_snapshot_cache PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_constant_snapshot_cache PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_constant_snapshot_cache
        COMMAND test_constant_snapshot_cache)

    add_executable(test_rsx_fp_snapshot libs/video/tests/test_rsx_fp_snapshot.c)
    target_include_directories(test_rsx_fp_snapshot PRIVATE libs/video)
    add_executable(test_rsx_fp_metadata_assoc
        libs/video/tests/test_fp_metadata_assoc.c
        libs/video/rsx_fp_decompiler.c)
    target_include_directories(test_rsx_fp_metadata_assoc PRIVATE include libs/video)
    if(MSVC)
        target_compile_options(test_rsx_fp_snapshot PRIVATE /UNDEBUG)
        target_compile_options(test_rsx_fp_metadata_assoc PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_fp_snapshot PRIVATE -UNDEBUG)
        target_compile_options(test_rsx_fp_metadata_assoc PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_fp_snapshot COMMAND test_rsx_fp_snapshot)
    foreach(_assoc IN ITEMS 0 1)
        foreach(_partial IN ITEMS 0 1)
            foreach(_lazy IN ITEMS 0 1)
                add_test(NAME rsx_fp_metadata_${_assoc}_${_partial}_${_lazy}
                    COMMAND test_rsx_fp_metadata_assoc)
                set_tests_properties(rsx_fp_metadata_${_assoc}_${_partial}_${_lazy} PROPERTIES
                    ENVIRONMENT "RSX_FP_METADATA_ASSOC=${_assoc};RSX_FP_METADATA_PARTIAL_REFRESH=${_partial};RSX_FP_METADATA_LAZY_CONSTANTS=${_lazy};RSX_FP_METADATA_DIRTY_MASK=0")
                add_test(NAME rsx_fp_metadata_${_assoc}_${_partial}_${_lazy}_indexed
                    COMMAND test_rsx_fp_metadata_assoc)
                set_tests_properties(rsx_fp_metadata_${_assoc}_${_partial}_${_lazy}_indexed PROPERTIES
                    ENVIRONMENT "RSX_FP_METADATA_ASSOC=${_assoc};RSX_FP_METADATA_PARTIAL_REFRESH=${_partial};RSX_FP_METADATA_LAZY_CONSTANTS=${_lazy};RSX_FP_METADATA_DIRTY_MASK=1")
            endforeach()
        endforeach()
    endforeach()

    add_executable(test_rsx_fp_dirty_mask libs/video/tests/test_rsx_fp_dirty_mask.c)
    target_include_directories(test_rsx_fp_dirty_mask PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_fp_dirty_mask PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_fp_dirty_mask PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_fp_dirty_mask COMMAND test_rsx_fp_dirty_mask)

    add_executable(test_rsx_raw_frequency libs/video/tests/test_rsx_raw_frequency.c)
    target_include_directories(test_rsx_raw_frequency PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_raw_frequency PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_raw_frequency PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_raw_frequency COMMAND test_rsx_raw_frequency)

    add_executable(test_rsx_surface_membership libs/video/tests/test_rsx_surface_membership.c)
    target_include_directories(test_rsx_surface_membership PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_surface_membership PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_surface_membership PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_surface_membership COMMAND test_rsx_surface_membership)

    add_executable(test_rsx_texture_slot_picker libs/video/tests/test_rsx_texture_slot_picker.c)
    target_include_directories(test_rsx_texture_slot_picker PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_texture_slot_picker PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_texture_slot_picker PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_texture_slot_picker COMMAND test_rsx_texture_slot_picker)
    add_executable(test_rsx_texture_watch_shadow libs/video/tests/test_rsx_texture_watch_shadow.c)
    target_include_directories(test_rsx_texture_watch_shadow PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_texture_watch_shadow PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_texture_watch_shadow PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_texture_watch_shadow COMMAND test_rsx_texture_watch_shadow)
    add_executable(test_scene_caches libs/video/tests/test_scene_caches.c)
    target_include_directories(test_scene_caches PRIVATE libs/video runtime/spu)
    if(MSVC)
        target_compile_options(test_scene_caches PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_scene_caches PRIVATE -UNDEBUG)
    endif()
    add_test(NAME scene_caches COMMAND test_scene_caches)

    add_executable(test_rsx_sampler_table_index libs/video/tests/test_rsx_sampler_table_index.c)
    target_include_directories(test_rsx_sampler_table_index PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_sampler_table_index PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_sampler_table_index PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_sampler_table_index COMMAND test_rsx_sampler_table_index)

    add_executable(test_rsx_sampler_draw_cache libs/video/tests/test_rsx_sampler_draw_cache.c)
    target_include_directories(test_rsx_sampler_draw_cache PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_sampler_draw_cache PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_sampler_draw_cache PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_sampler_draw_cache COMMAND test_rsx_sampler_draw_cache)

    add_executable(test_rsx_raw_upload_capacity libs/video/tests/test_rsx_raw_upload_capacity.c)
    target_include_directories(test_rsx_raw_upload_capacity PRIVATE include libs/video)
    if(MSVC)
        target_compile_options(test_rsx_raw_upload_capacity PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_raw_upload_capacity PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_raw_upload_capacity COMMAND test_rsx_raw_upload_capacity)
    add_executable(test_rsx_raw_upload_persistent libs/video/tests/test_rsx_raw_upload_persistent.c)
    target_include_directories(test_rsx_raw_upload_persistent PRIVATE include libs/video)
    if(MSVC)
        target_compile_options(test_rsx_raw_upload_persistent PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_raw_upload_persistent PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_raw_upload_persistent COMMAND test_rsx_raw_upload_persistent)
    add_executable(test_rsx_draw_run_extended libs/video/tests/test_rsx_draw_run_extended.c)
    target_include_directories(test_rsx_draw_run_extended PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_draw_run_extended PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_draw_run_extended PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_draw_run_extended COMMAND test_rsx_draw_run_extended)

    add_executable(test_rsx_vp_bulk libs/video/tests/test_rsx_vp_bulk.c)
    target_include_directories(test_rsx_vp_bulk PRIVATE libs/video)
    add_executable(test_rsx_vp_bulk_scalar libs/video/tests/test_rsx_vp_bulk.c)
    target_include_directories(test_rsx_vp_bulk_scalar PRIVATE libs/video)
    target_compile_definitions(test_rsx_vp_bulk_scalar PRIVATE RSX_VP_BULK_FORCE_SCALAR=1)
    if(MSVC)
        target_compile_options(test_rsx_vp_bulk PRIVATE /UNDEBUG)
        target_compile_options(test_rsx_vp_bulk_scalar PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_vp_bulk PRIVATE -UNDEBUG)
        target_compile_options(test_rsx_vp_bulk_scalar PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_vp_bulk COMMAND test_rsx_vp_bulk)
    add_test(NAME rsx_vp_bulk_scalar COMMAND test_rsx_vp_bulk_scalar)

    add_executable(test_rsx_draw_run libs/video/tests/test_rsx_draw_run.c)
    target_include_directories(test_rsx_draw_run PRIVATE libs/video)
    if(MSVC)
        target_compile_options(test_rsx_draw_run PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_draw_run PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_draw_run COMMAND test_rsx_draw_run)

    add_executable(test_rsx_raw_restart libs/video/tests/test_rsx_raw_restart.c)
    target_include_directories(test_rsx_raw_restart PRIVATE include libs/video)
    if(MSVC)
        target_compile_options(test_rsx_raw_restart PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_raw_restart PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_raw_restart COMMAND test_rsx_raw_restart)

    add_executable(test_rsx_raw_upload_assoc libs/video/tests/test_rsx_raw_upload_assoc.c)
    target_include_directories(test_rsx_raw_upload_assoc PRIVATE include libs/video)
    add_executable(test_rsx_raw_upload_cache libs/video/tests/test_raw_upload_cache.c)
    target_include_directories(test_rsx_raw_upload_cache PRIVATE include libs/video)
    if(MSVC)
        target_compile_options(test_rsx_raw_upload_assoc PRIVATE /UNDEBUG)
        target_compile_options(test_rsx_raw_upload_cache PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_raw_upload_assoc PRIVATE -UNDEBUG)
        target_compile_options(test_rsx_raw_upload_cache PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_raw_upload_assoc COMMAND test_rsx_raw_upload_assoc)
    add_test(NAME rsx_raw_upload_cache COMMAND test_rsx_raw_upload_cache)

    # Texture decoding has exact-byte host tests: exercise the active SIMD
    # dispatch, its forced-scalar fallback, and the standalone SSE2 helpers.
    add_executable(test_rsx_texture_layout
        libs/video/tests/test_texture_layout.c
        libs/video/rsx_texture_layout.c)
    target_include_directories(test_rsx_texture_layout PRIVATE include libs/video)
    add_test(NAME rsx_texture_layout COMMAND test_rsx_texture_layout)

    add_executable(test_rsx_texture_layout_scalar
        libs/video/tests/test_texture_layout.c
        libs/video/rsx_texture_layout.c)
    target_include_directories(test_rsx_texture_layout_scalar PRIVATE include libs/video)
    target_compile_definitions(test_rsx_texture_layout_scalar PRIVATE
        RSX_TEXTURE_FORCE_SCALAR=1)
    add_test(NAME rsx_texture_layout_scalar COMMAND test_rsx_texture_layout_scalar)

    add_executable(test_rsx_texture_simd
        libs/video/tests/test_texture_simd.c)
    target_include_directories(test_rsx_texture_simd PRIVATE libs/video)
    add_test(NAME rsx_texture_simd COMMAND test_rsx_texture_simd)
    set_tests_properties(rsx_texture_simd PROPERTIES SKIP_RETURN_CODE 77)

    if(WIN32)
        add_executable(test_d3d12_srv_cache
            libs/video/tests/test_d3d12_srv_cache.c)
        target_include_directories(test_d3d12_srv_cache PRIVATE libs/video)
        target_compile_definitions(test_d3d12_srv_cache PRIVATE _CRT_SECURE_NO_WARNINGS)
        if(MSVC)
            target_compile_options(test_d3d12_srv_cache PRIVATE /UNDEBUG)
        else()
            target_compile_options(test_d3d12_srv_cache PRIVATE -UNDEBUG)
        endif()
        add_test(NAME d3d12_srv_cache COMMAND test_d3d12_srv_cache)
        set_tests_properties(d3d12_srv_cache PROPERTIES TIMEOUT 30)
        add_executable(test_d3d12_srv_cache_extended
            libs/video/tests/test_d3d12_srv_cache_extended.c)
        target_include_directories(test_d3d12_srv_cache_extended PRIVATE libs/video)
        target_compile_definitions(test_d3d12_srv_cache_extended PRIVATE _CRT_SECURE_NO_WARNINGS)
        if(MSVC)
            target_compile_options(test_d3d12_srv_cache_extended PRIVATE /UNDEBUG)
        else()
            target_compile_options(test_d3d12_srv_cache_extended PRIVATE -UNDEBUG)
        endif()
        add_test(NAME d3d12_srv_cache_extended COMMAND test_d3d12_srv_cache_extended)
        set_tests_properties(d3d12_srv_cache_extended PROPERTIES TIMEOUT 30)
        add_executable(test_d3d12_srv_batch_pinset
            libs/video/tests/test_d3d12_srv_batch_pinset.c)
        target_include_directories(test_d3d12_srv_batch_pinset PRIVATE libs/video)
        target_compile_definitions(test_d3d12_srv_batch_pinset PRIVATE _CRT_SECURE_NO_WARNINGS)
        if(MSVC)
            target_compile_options(test_d3d12_srv_batch_pinset PRIVATE /UNDEBUG)
        else()
            target_compile_options(test_d3d12_srv_batch_pinset PRIVATE -UNDEBUG)
        endif()
        add_test(NAME d3d12_srv_batch_pinset COMMAND test_d3d12_srv_batch_pinset)
        set_tests_properties(d3d12_srv_batch_pinset PROPERTIES TIMEOUT 30)

        add_executable(test_vertex_raw_gpu
            libs/video/tests/test_vertex_raw_gpu.c
            libs/video/rsx_vertex_fetch.c
            libs/video/rsx_vp_decompiler.c)
        target_include_directories(test_vertex_raw_gpu PRIVATE include libs/video)
        target_compile_definitions(test_vertex_raw_gpu PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(test_vertex_raw_gpu PRIVATE d3d12 dxgi d3dcompiler)
        if(MSVC)
            target_compile_options(test_vertex_raw_gpu PRIVATE /UNDEBUG)
        else()
            target_compile_options(test_vertex_raw_gpu PRIVATE -UNDEBUG)
        endif()
        add_test(NAME vertex_raw_gpu COMMAND test_vertex_raw_gpu)
        set_tests_properties(vertex_raw_gpu PROPERTIES TIMEOUT 60)
    endif()
    add_executable(test_rsx_gpu_wait tests/test_rsx_gpu_wait.c)
    target_include_directories(test_rsx_gpu_wait PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/libs/video")
    add_test(NAME rsx_gpu_wait COMMAND test_rsx_gpu_wait)
    add_executable(test_rsx_fence_wait tests/test_rsx_fence_wait.c)
    target_include_directories(test_rsx_fence_wait PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/libs/video")
    add_test(NAME rsx_fence_wait COMMAND test_rsx_fence_wait)

    # vmx_fmaf (fused multiply-add without a libm call per lane) against fmaf.
    # Without -mfma it takes the double-rounding path; with it, the builtin.
    add_executable(test_vmx_fmaf tests/test_vmx_fmaf.c)
    target_compile_options(test_vmx_fmaf PRIVATE -UNDEBUG)
    if(NOT MSVC AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
        target_compile_options(test_vmx_fmaf PRIVATE -mno-fma)
    endif()
    if(NOT WIN32)
        target_link_libraries(test_vmx_fmaf PRIVATE m)
    endif()
    add_test(NAME vmx_fmaf COMMAND test_vmx_fmaf)
    add_executable(test_vmx_msum tests/test_vmx_msum.c)
    target_compile_options(test_vmx_msum PRIVATE -UNDEBUG)
    add_test(NAME vmx_msum COMMAND test_vmx_msum)
    add_executable(test_vmx_msum_scalar tests/test_vmx_msum.c)
    target_compile_definitions(test_vmx_msum_scalar PRIVATE PPU_VMX_FORCE_SCALAR=1)
    target_compile_options(test_vmx_msum_scalar PRIVATE -UNDEBUG)
    add_test(NAME vmx_msum_scalar COMMAND test_vmx_msum_scalar)
    add_executable(test_vmx_msum_sat tests/test_vmx_msum_sat.c)
    target_compile_options(test_vmx_msum_sat PRIVATE -UNDEBUG)
    add_test(NAME vmx_msum_sat COMMAND test_vmx_msum_sat)
    add_executable(test_vmx_msum_sat_scalar tests/test_vmx_msum_sat.c)
    target_compile_definitions(test_vmx_msum_sat_scalar PRIVATE PPU_VMX_FORCE_SCALAR=1)
    target_compile_options(test_vmx_msum_sat_scalar PRIVATE -UNDEBUG)
    add_test(NAME vmx_msum_sat_scalar COMMAND test_vmx_msum_sat_scalar)
    add_executable(test_ppu_paged_registry tests/test_ppu_paged_registry.cpp)
    target_compile_options(test_ppu_paged_registry PRIVATE -UNDEBUG)
    add_test(NAME ppu_paged_registry COMMAND test_ppu_paged_registry)
    add_executable(test_jq_ready_heads tests/test_jq_ready_heads.c)
    add_test(NAME jq_ready_heads COMMAND test_jq_ready_heads)
    add_executable(test_jq_wait_priority tests/test_jq_wait_priority.c)
    add_test(NAME jq_wait_priority COMMAND test_jq_wait_priority)
    add_executable(test_jq_image_assoc tests/test_jq_image_assoc.c)
    add_executable(test_spu_native_pool tests/test_spu_native_parallel.c)
    find_package(Threads REQUIRED)
    target_link_libraries(test_spu_native_pool PRIVATE Threads::Threads)
    if(NOT WIN32)
        target_link_libraries(test_spu_native_pool PRIVATE m)
    endif()
    foreach(_target test_jq_image_assoc test_spu_native_pool)
        if(MSVC)
            target_compile_options(${_target} PRIVATE /UNDEBUG)
        else()
            target_compile_options(${_target} PRIVATE -UNDEBUG)
        endif()
    endforeach()
    add_executable(test_rsx_morton_components tests/test_rsx_morton_components.c)
    if(MSVC)
        target_compile_options(test_rsx_morton_components PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_morton_components PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_morton_components COMMAND test_rsx_morton_components)
    set_tests_properties(rsx_morton_components PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME jq_image_assoc COMMAND test_jq_image_assoc)
    add_test(NAME spu_native_pool COMMAND test_spu_native_pool)
    add_executable(test_rsx_constant_generation tests/test_rsx_constant_generation.c)
    add_test(NAME rsx_constant_generation COMMAND test_rsx_constant_generation)
    if(WIN32)
        add_executable(test_spu_job_write_watch runtime/spu/tests/test_spu_job_write_watch.c)
        add_test(NAME spu_job_write_watch COMMAND test_spu_job_write_watch)
        set_tests_properties(spu_job_write_watch PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    add_executable(test_rsx_depth_slot_index libs/video/tests/test_rsx_depth_slot_index.c)
    add_test(NAME rsx_depth_slot_index COMMAND test_rsx_depth_slot_index)
    add_executable(test_jq_id_index tests/test_jq_id_index.c)
    target_compile_options(test_jq_id_index PRIVATE -UNDEBUG)
    add_test(NAME jq_id_index COMMAND test_jq_id_index)
    add_executable(test_rsx_texture_registry tests/test_rsx_texture_registry.c)
    if(MSVC)
        target_compile_options(test_rsx_texture_registry PRIVATE /UNDEBUG)
    else()
        target_compile_options(test_rsx_texture_registry PRIVATE -UNDEBUG)
    endif()
    add_test(NAME rsx_texture_registry COMMAND test_rsx_texture_registry)
    add_executable(test_audio_channel_simd tests/test_audio_channel_simd.c)
    if(MSVC)
        target_compile_options(test_audio_channel_simd PRIVATE /UNDEBUG /fp:strict)
    else()
        target_compile_options(test_audio_channel_simd PRIVATE -UNDEBUG -ffp-contract=off)
    endif()
    add_test(NAME audio_channel_simd COMMAND test_audio_channel_simd)
    add_executable(test_spu_const_shuffle tests/test_spu_const_shuffle.c)
    target_compile_options(test_spu_const_shuffle PRIVATE -UNDEBUG)
    if(PS3RECOMP_HAS_MSSE41)
        target_compile_options(test_spu_const_shuffle PRIVATE -msse4.1)
    endif()
    if(NOT WIN32)
        target_link_libraries(test_spu_const_shuffle PRIVATE m)
    endif()
    add_test(NAME spu_const_shuffle COMMAND test_spu_const_shuffle)
    add_executable(test_rsx_vp_generation tests/test_rsx_vp_generation.c)
    target_compile_options(test_rsx_vp_generation PRIVATE -UNDEBUG)
    add_test(NAME rsx_vp_generation COMMAND test_rsx_vp_generation)
    set_tests_properties(vmx_fmaf PROPERTIES TIMEOUT 120)

    # Current colors are explicit shader inputs even when they equal the
    # hardware default; exercise both compact fetch entry points without a GPU.
    add_executable(test_vertex_current_color
        libs/video/tests/test_vertex_current_color.c
        libs/video/rsx_vertex_compact.c
        libs/video/rsx_dispatch.c)
    target_include_directories(test_vertex_current_color PRIVATE include libs/video)
    add_test(NAME vertex_current_color COMMAND test_vertex_current_color)

    # cellAudio's mixer pacing decision (libs/audio/audio_pace.h) against a
    # simulated clock and device queue: pure, so no runtime and no host audio.
    # The pacing is POSIX-only (WASAPI is untouched) and so is the test's clock.
    if(NOT WIN32)
        add_executable(test_audio_pace libs/audio/tests/test_audio_pace.c)
        add_test(NAME audio_pace COMMAND test_audio_pace)
    endif()
    # The clock GET_REPORT stamps reports with, and its drain-time scale.
    add_executable(test_gcm_report_clock libs/video/tests/test_gcm_report_clock.c)
    target_include_directories(test_gcm_report_clock PRIVATE include libs/video)
    if(NOT MSVC)
        target_link_libraries(test_gcm_report_clock PRIVATE m)
    endif()
    add_test(NAME gcm_report_clock COMMAND test_gcm_report_clock)


    find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ppu_adjacent_memory_generator
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_ppu_memory_runs.py")
        add_test(NAME xrd664_followup_helpers
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_xrd664_followup_helpers.py")
        add_test(NAME rsx_draw_template_fields
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_rsx_draw_template_fields.py")
        add_test(NAME spu_region_generator
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_region_opts.py")
        add_test(NAME spu_loop_candidate_discovery
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_discover_spu_loop_candidates.py")
        add_test(NAME spu_const_shuffle_proof
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_const_shuffle.py")
        add_test(NAME sys_event_flag_targeted
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_sys_event_flag_targeted.py")
        set_tests_properties(sys_event_flag_targeted PROPERTIES TIMEOUT 240)
        if(NOT WIN32)
            add_test(NAME rsx_texture_decode_profiles
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_rsx_texture_decode.py")
            set_tests_properties(rsx_texture_decode_profiles PROPERTIES TIMEOUT 300)
            add_test(NAME spu_mfc_owner_lookup
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_mfc_lookup_cache.py")
            set_tests_properties(spu_mfc_owner_lookup PROPERTIES TIMEOUT 300)
        endif()
        add_test(NAME ppu_static_callsites
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_ppu_static_callsites.py")
        add_test(NAME ppu_hle_toc
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_ppu_hle_toc.py")
        add_test(NAME ppu_function_splice
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_ppu_function_splice.py")
        add_test(NAME check_public_tree
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_check_public_tree.py")
        add_test(NAME fetch_sdk_pins
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_fetch_sdk_pins.py")
        add_test(NAME spinlock_word_width
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spinlock_word_width.py")
        add_test(NAME spurs_task_exit_code_initialize
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spurs_task_exit_code_initialize.py")
        add_test(NAME spurs_taskset_size
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spurs_taskset_size.py")
        add_test(NAME spu_sdcrz
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_sdcrz.py")
        add_test(NAME spu_dma_repeat
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_dma_repeat.py")
        add_test(NAME ppu_thread_syscall_slots
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_ppu_thread_syscall_slots.py")
        add_test(NAME spu_lifter_invalid_dp
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_lifter_invalid_dp.py")
        add_test(NAME spu_lifter_cfl_scale
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_lifter_cfl_scale.py")
    endif()
    if(NOT WIN32)
        find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME spu_interpreter_mpyui
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_interpreter_mpyui.py")
            add_test(NAME spu_interpreter_double_arithmetic
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_interpreter_double_arithmetic.py")
            add_test(NAME spu_interpreter_rothmi
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_interpreter_rothmi.py")
            add_test(NAME spu_interpreter_xorbi
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_spu_interpreter_xorbi.py")
            add_test(NAME ppu_ctr64
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_ppu_ctr64.py")
            add_test(NAME spu_fnms_zero_extended
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_spu_fnms_zero_extended.py")
        endif()
    endif()
    find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME loaded_image_memory
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_loaded_image_memory.py")
        add_test(NAME loader_memory_domain
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_loader_memory_domain.py")
        add_test(NAME mmapper_hle_heap
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_mmapper_hle_heap.py")
        add_test(NAME user_memory_domain
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_user_memory_domain.py")
    endif()
endif()

# Vulkan backend bring-up smoke test (Linux and Windows): loader, optional
# window, pump, present and shutdown, twice, with no command stream.
if(PS3RECOMP_RSX_VULKAN)
    add_executable(test_vulkan_backend_smoke
        libs/video/tests/test_vulkan_backend_smoke.c
        runtime/host/host_stubs.c
    )
    target_link_libraries(test_vulkan_backend_smoke PRIVATE ps3recomp_runtime)
    if(NOT WIN32)
        target_link_libraries(test_vulkan_backend_smoke PRIVATE m)
    endif()
    target_include_directories(test_vulkan_backend_smoke PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${PS3RECOMP_VULKAN_INCLUDE_DIR}"
    )
    set_target_properties(test_vulkan_backend_smoke PROPERTIES LINKER_LANGUAGE CXX)
endif()

# ---------------------------------------------------------------------------
# POSIX host harness
# ---------------------------------------------------------------------------
# Drives the cellGcm -> RSX -> backend bridge with no lifted game, so a backend
# can be brought up and regression-tested without a game binary or a recompiler
# run. Builds on any POSIX host: it picks Metal on Apple and the null backend's
# headless software path everywhere else, so Linux -- which has no real backend
# yet -- can still run the whole guest command stream end to end in CI.
if(UNIX)
    add_executable(ps3recomp_host
        runtime/host/host_posix.c
        runtime/host/host_stubs.c
    )
    target_link_libraries(ps3recomp_host PRIVATE ps3recomp_runtime)
    if(NOT WIN32)
        # glibc keeps the math functions in a separate library; MSVC does not.
        target_link_libraries(ps3recomp_host PRIVATE m)
    endif()
    target_include_directories(ps3recomp_host PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )
    # The runtime carries C++ (and, with translation on, spirv-cross), so the
    # C++ driver must do the final link or the standard library goes missing.
    set_target_properties(ps3recomp_host PROPERTIES LINKER_LANGUAGE CXX)

    # Guest shader translation, decompilers -> HLSL -> MSL, with no GPU: the
    # regression net for the Metal backend's shader path on every platform.
    if(PS3RECOMP_MSL_TRANSLATION)
        add_executable(test_shader_msl
            libs/video/tests/test_shader_msl.c
            libs/video/rsx_shader_msl.cpp
            libs/video/rsx_vp_decompiler.c
            libs/video/rsx_fp_decompiler.c
        )
        target_include_directories(test_shader_msl PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
        )
        target_link_libraries(test_shader_msl PRIVATE ps3recomp_msl_translation)

        # The polygon offset through the engine and the Metal backend on the
        # GPU; the guest programs need the translation above.
        if(APPLE)
            add_executable(test_metal_poly_offset
                libs/video/tests/test_metal_poly_offset.m
                libs/video/rsx_tiling.c
                libs/video/rsx_shader_msl.cpp
                libs/video/rsx_dispatch.c
                libs/video/rsx_vertex_compact.c
                libs/video/rsx_texture_layout.c
                libs/video/rsx_vp_decompiler.c
                libs/video/rsx_fp_decompiler.c
            )
            set_source_files_properties(
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/tests/test_metal_poly_offset.m"
                PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
            target_include_directories(test_metal_poly_offset PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
                "${CMAKE_CURRENT_SOURCE_DIR}/include"
            )
            target_link_libraries(test_metal_poly_offset PRIVATE
                ps3recomp_msl_translation
                "-framework Metal" "-framework QuartzCore" "-framework AppKit")
            # Only what the engine and the backend reach; the rest of the
            # runtime is not linked in.
            target_link_options(test_metal_poly_offset PRIVATE "-Wl,-dead_strip")

            # The depth-bounds test, which Metal does not have, emulated in
            # the fragment program; the same way.
            add_executable(test_metal_depth_bounds
                libs/video/tests/test_metal_depth_bounds.m
                libs/video/rsx_shader_msl.cpp
                libs/video/rsx_dispatch.c
                libs/video/rsx_vertex_compact.c
                libs/video/rsx_texture_layout.c
                libs/video/rsx_vp_decompiler.c
                libs/video/rsx_fp_decompiler.c
                libs/video/rsx_tiling.c
            )
            set_source_files_properties(
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/tests/test_metal_depth_bounds.m"
                PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
            target_include_directories(test_metal_depth_bounds PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
                "${CMAKE_CURRENT_SOURCE_DIR}/include"
            )
            target_link_libraries(test_metal_depth_bounds PRIVATE
                ps3recomp_msl_translation
                "-framework Metal" "-framework QuartzCore" "-framework AppKit")
            target_link_options(test_metal_depth_bounds PRIVATE "-Wl,-dead_strip")

            # SET_ZMIN_MAX_CONTROL's depth clamp, the same way.
            add_executable(test_metal_depth_clamp
                libs/video/tests/test_metal_depth_clamp.m
                libs/video/rsx_shader_msl.cpp
                libs/video/rsx_dispatch.c
                libs/video/rsx_vertex_compact.c
                libs/video/rsx_texture_layout.c
                libs/video/rsx_vp_decompiler.c
                libs/video/rsx_fp_decompiler.c
                libs/video/rsx_tiling.c
            )
            set_source_files_properties(
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/tests/test_metal_depth_clamp.m"
                PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
            target_include_directories(test_metal_depth_clamp PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
                "${CMAKE_CURRENT_SOURCE_DIR}/include"
            )
            target_link_libraries(test_metal_depth_clamp PRIVATE
                ps3recomp_msl_translation
                "-framework Metal" "-framework QuartzCore" "-framework AppKit")
            target_link_options(test_metal_depth_clamp PRIVATE "-Wl,-dead_strip")

            # Point size (SET_POINT_SIZE, the output mask's point-size bit)
            # through the engine and the Metal backend: one point drawn, the
            # pixels it lit counted.
            add_executable(test_metal_point_size
                libs/video/tests/test_metal_point_size.m
                libs/video/rsx_shader_msl.cpp
                libs/video/rsx_dispatch.c
                libs/video/rsx_vertex_compact.c
                libs/video/rsx_texture_layout.c
                libs/video/rsx_vp_decompiler.c
                libs/video/rsx_fp_decompiler.c
                libs/video/rsx_tiling.c
            )
            set_source_files_properties(
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/tests/test_metal_point_size.m"
                PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
            target_include_directories(test_metal_point_size PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
                "${CMAKE_CURRENT_SOURCE_DIR}/include"
            )
            target_link_libraries(test_metal_point_size PRIVATE
                ps3recomp_msl_translation
                "-framework Metal" "-framework QuartzCore" "-framework AppKit")
            target_link_options(test_metal_point_size PRIVATE "-Wl,-dead_strip")
        endif()
    endif()

    # The HLSL -> SPIR-V translation cache, memory and disk. Needs glslang
    # only, no GPU.
    if(PS3RECOMP_SPIRV_TRANSLATION)
        add_executable(test_shader_spirv
            libs/video/tests/test_shader_spirv.c
            libs/video/rsx_shader_spirv.cpp
        )
        target_include_directories(test_shader_spirv PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
        )
        target_link_libraries(test_shader_spirv PRIVATE glslang::glslang glslang::SPIRV)
        if(TARGET glslang::glslang-default-resource-limits)
            target_link_libraries(test_shader_spirv PRIVATE
                glslang::glslang-default-resource-limits)
        endif()
        set_target_properties(test_shader_spirv PROPERTIES LINKER_LANGUAGE CXX)

        # Direct and read-back engine presents leave the same frame
        # (PS3RECOMP_VK_DIRECT_PRESENT). Needs a Vulkan device (lavapipe in
        # CI); skips without one.
        if(SDL2_FOUND)
            add_executable(test_vulkan_direct_present
                libs/video/tests/test_vulkan_direct_present.c
                libs/video/rsx_shader_spirv.cpp
                libs/video/rsx_draw_engine.c
                libs/video/rsx_dispatch.c
                libs/video/rsx_vertex_compact.c
                libs/video/rsx_vertex_fetch.c
                libs/video/rsx_texture_layout.c
                libs/video/rsx_vp_decompiler.c
                libs/video/rsx_fp_decompiler.c
                libs/video/rsx_tiling.c
            )
            set_source_files_properties(
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video/tests/test_vulkan_direct_present.c"
                PROPERTIES COMPILE_DEFINITIONS PS3RECOMP_RSX_VULKAN=1)
            target_include_directories(test_vulkan_direct_present PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
                "${CMAKE_CURRENT_SOURCE_DIR}/include"
            )
            if(TARGET SDL2::SDL2)
                target_link_libraries(test_vulkan_direct_present PRIVATE SDL2::SDL2)
            else()
                target_include_directories(test_vulkan_direct_present PRIVATE ${SDL2_INCLUDE_DIRS})
                target_link_libraries(test_vulkan_direct_present PRIVATE ${SDL2_LIBRARIES})
            endif()
            target_link_libraries(test_vulkan_direct_present PRIVATE
                glslang::glslang glslang::SPIRV ${CMAKE_DL_LIBS} Threads::Threads m)
            if(TARGET glslang::glslang-default-resource-limits)
                target_link_libraries(test_vulkan_direct_present PRIVATE
                    glslang::glslang-default-resource-limits)
            endif()
            set_target_properties(test_vulkan_direct_present PROPERTIES LINKER_LANGUAGE CXX)
        endif()
    endif()
endif()

# ---------------------------------------------------------------------------
# PPU boot smoke title
# ---------------------------------------------------------------------------
# The one target that LINKS AND RUNS the PPU boot scaffold. runtime/ppu/ is the
# game-agnostic boot path every port is built on, and nothing here has ever
# built it: it #includes the lifter's per-game ppu_recomp.h, so
# tools/check_ppu_scaffold.py compiles it against a stub header and stops
# there. Compiling is not running, and on POSIX the loader, the NID bridge, the
# lv2 syscalls, guest threads, the frame clock and the RSX backend had never
# once run together.
#
# runtime/ppu/tests/smoke/ supplies what was missing: a hand-written program in
# the lifter's ABI, and tools/make_smoke_elf.py writes both the PPU ELF it is
# loaded from and the ppu_recomp.h it compiles against -- the header from
# ppu_lifter.py's own HEADER_PREAMBLE, so the synthetic title cannot drift away
# from the ABI a real one gets.
#
# The HLE NID table is generated exactly as a port generates it, so the smoke
# title's firmware imports resolve through the same bridge a game's do.
if(UNIX)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(NOT Python3_Interpreter_FOUND)
        message(STATUS "  Boot smoke:   no python3; ps3recomp_boot_smoke not built")
    else()
        set(SMOKE_GEN "${CMAKE_CURRENT_BINARY_DIR}/smoke")

        add_custom_command(
            OUTPUT "${SMOKE_GEN}/smoke.elf" "${SMOKE_GEN}/ppu_recomp.h"
            COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_smoke_elf.py"
                    --out    "${SMOKE_GEN}/smoke.elf"
                    --header "${SMOKE_GEN}/ppu_recomp.h"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_smoke_elf.py"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/ppu_lifter.py"
            COMMENT "Generating the smoke title's image and ppu_recomp.h")

        add_custom_command(
            OUTPUT "${SMOKE_GEN}/ppu_hle_nids.cpp"
            COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_hle_nids.py"
                    --out "${SMOKE_GEN}/ppu_hle_nids.cpp" --all
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_hle_nids.py"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/nid_database.py"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/hle_special_exports.json"
            COMMENT "Generating the HLE NID -> handler table")

        add_executable(ps3recomp_boot_smoke
            runtime/ppu/tests/boot_main.cpp
            runtime/ppu/tests/smoke/smoke_recomp.c
            runtime/ppu/ppu_loader.cpp
            runtime/ppu/ppu_hle.cpp
            runtime/ppu/ppu_fs.cpp
            runtime/ppu/ppu_sysprx.cpp
            "${SMOKE_GEN}/ppu_hle_nids.cpp"
            "${SMOKE_GEN}/ppu_recomp.h"
        )
        target_include_directories(ps3recomp_boot_smoke PRIVATE
            "${SMOKE_GEN}"                                  # the generated ppu_recomp.h
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/ppu"
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/spu"
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/memory"
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/syscalls"
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/platform"
            "${CMAKE_CURRENT_SOURCE_DIR}/libs/video"
        )
        target_link_libraries(ps3recomp_boot_smoke PRIVATE ps3recomp_runtime)
        set_target_properties(ps3recomp_boot_smoke PROPERTIES LINKER_LANGUAGE CXX)

        # Where the runnable image lands, so CI and a developer both say
        #   ./build/ps3recomp_boot_smoke build/smoke/smoke.elf
        message(STATUS "  Boot smoke:   ps3recomp_boot_smoke + smoke/smoke.elf")

        # The same lift again, arranged the way a port's own tree arranges one:
        # the generated ppu_recomp.h and the lifted source in one directory,
        # which is what templates/project wants for -DRECOMP_DIR. The header is
        # generated into the build tree and the source lives in the repository,
        # so a directory holding both has to be made rather than pointed at.
        #
        # This is what lets CI build the project template against a real lift
        # and run it -- the check that a port started from templates/project
        # still boots, on a platform where it can be run.
        set(SMOKE_LIFT "${SMOKE_GEN}/lift")
        set(SMOKE_LIFT_SRC
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/ppu/tests/smoke/smoke_recomp.c")
        add_custom_command(
            OUTPUT "${SMOKE_LIFT}/ppu_recomp.h" "${SMOKE_LIFT}/smoke_recomp.c"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${SMOKE_LIFT}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${SMOKE_GEN}/ppu_recomp.h" "${SMOKE_LIFT}/ppu_recomp.h"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${SMOKE_LIFT_SRC}" "${SMOKE_LIFT}/smoke_recomp.c"
            DEPENDS "${SMOKE_GEN}/ppu_recomp.h" "${SMOKE_LIFT_SRC}"
            COMMENT "Staging the smoke title's lift as a RECOMP_DIR")
        add_custom_target(ps3recomp_smoke_lift ALL
            DEPENDS "${SMOKE_LIFT}/ppu_recomp.h" "${SMOKE_LIFT}/smoke_recomp.c")
        message(STATUS "  Smoke lift:   smoke/lift (a RECOMP_DIR for templates/project)")
    endif()
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
install(TARGETS ps3recomp_runtime
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
)

install(DIRECTORY include/ps3emu
    DESTINATION include
    FILES_MATCHING PATTERN "*.h"
)

# ---------------------------------------------------------------------------
# Summary
# ---------------------------------------------------------------------------
message(STATUS "")
message(STATUS "ps3recomp runtime v${PROJECT_VERSION}")
message(STATUS "  C compiler:   ${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION}")
message(STATUS "  C++ compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  Build type:   ${CMAKE_BUILD_TYPE}")
message(STATUS "")
