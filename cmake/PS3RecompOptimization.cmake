# One XRD opt-in for CPU and experimental XRD664 build paths.
# Resolve per-feature overrides without creating sticky cache defaults.
# The legacy CPU-only switch still has its historical scope.
include_guard(DIRECTORY)
option(PS3RECOMP_XRD_OPTIMIZE "Enable XRD CPU, SPU and D3D12 build optimizations" OFF)
option(PS3RECOMP_OPTIMIZE "Legacy CPU-only optimization profile" OFF)
mark_as_advanced(PS3RECOMP_OPTIMIZE)
# Preserve existing consumers of the old effective CPU-profile variable.
# An explicit new-profile ON always includes the legacy CPU group. Do not
# FORCE the legacy cache value: toggling XRD OFF restores its original value.
if(PS3RECOMP_XRD_OPTIMIZE)
    set(PS3RECOMP_OPTIMIZE ON)
endif()

function(ps3recomp_optimization_value name fallback)
    if(DEFINED ${name})
        if(${name})
            set(value ON)
        else()
            set(value OFF)
        endif()
        if(DEFINED CACHE{${name}})
            mark_as_advanced(${name})
        endif()
    else()
        set(value "${fallback}")
    endif()
    set(${name} "${value}" PARENT_SCOPE)
endfunction()

# Keep platform selection and the P5 victim-cache default explicit. This
# macro resolves values in the caller's scope, not in the CMake cache.
macro(ps3recomp_resolve_runtime_optimizations)
    foreach(_ps3_feature IN ITEMS
            PS3RECOMP_SPU_DRAIN_FAST_RETURN
            PS3RECOMP_SPU_LOOKUP_CACHE_HASH_MIX
            PS3RECOMP_PPU_VMX_SSE2
            PS3RECOMP_PPU_VMX_NATIVE_PERMUTE
            PS3RECOMP_AUDIO_SSE2_MIX)
        ps3recomp_optimization_value(${_ps3_feature} "${PS3RECOMP_OPTIMIZE}")
    endforeach()
    if(PS3RECOMP_OPTIMIZE OR _ps3_p5_victim_default)
        set(_ps3_victim_default ON)
    else()
        set(_ps3_victim_default OFF)
    endif()
    ps3recomp_optimization_value(PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE "${_ps3_victim_default}")
    if(WIN32)
        ps3recomp_optimization_value(PS3RECOMP_SPU_LOCKLINE_SRW "${PS3RECOMP_OPTIMIZE}")
        ps3recomp_optimization_value(PS3RECOMP_SPU_LOCKLINE_DEFER_CLOCK OFF)
    else()
        ps3recomp_optimization_value(PS3RECOMP_SPU_LOCKLINE_SRW OFF)
        ps3recomp_optimization_value(PS3RECOMP_SPU_LOCKLINE_DEFER_CLOCK "${PS3RECOMP_OPTIMIZE}")
    endif()
    # This is compiled when the SDK supports it, but still gated at runtime.
    ps3recomp_optimization_value(PS3RECOMP_D3D12_GPU_UPLOAD ON)
    foreach(_ps3_feature IN ITEMS
            PS3RECOMP_XRD664_WIDE_VMX
            PS3RECOMP_XRD664_SPU_HALFWORD
            PS3RECOMP_XRD664_SMALL_DMA
            PS3RECOMP_XRD664_SSE_ESTIMATES
            PS3RECOMP_XRD664_AVX2_INT_TO_FLOAT
            PS3RECOMP_XRD664_SSE_FLOAT_COMPARE
            PS3RECOMP_XRD664_X86_BYTE_MASKS
            PS3RECOMP_XRD664_AVX2_FLOAT_MUL
            PS3RECOMP_XRD664_AVX2_FLOAT_ADD
            PS3RECOMP_XRD664_AVX2_FMA_PACK
            PS3RECOMP_XRD664_AVX2_FLOAT_TO_INT
            PS3RECOMP_XRD664_AVX2_ESTIMATES
            PS3RECOMP_XRD664_X86_INTEGER_LANES)
        ps3recomp_optimization_value(${_ps3_feature} "${PS3RECOMP_XRD_OPTIMIZE}")
    endforeach()
    # Separate experiment: ordinary dependent FMA chains can regress.
    # Do not inherit this switch until a title-specific A/B justifies it.
    ps3recomp_optimization_value(PS3RECOMP_XRD664_AVX2_FMA_EXTENDED OFF)
    # Long reset-cache hits benefit; short and miss-heavy lists can regress.
    ps3recomp_optimization_value(PS3RECOMP_XRD664_RESET_SIMD_MATCH OFF)
    if(WIN32)
        ps3recomp_optimization_value(PS3RECOMP_XRD664_LOCK_SHARDS "${PS3RECOMP_XRD_OPTIMIZE}")
    else()
        ps3recomp_optimization_value(PS3RECOMP_XRD664_LOCK_SHARDS OFF)
    endif()
    # Triple buffering is a Windows D3D12 experiment. An explicit slot count
    # still wins. Unlike a CACHE default, this follows profile reconfiguration.
    if(DEFINED PS3RECOMP_D3D12_FRAME_COUNT)
        if(DEFINED CACHE{PS3RECOMP_D3D12_FRAME_COUNT})
            mark_as_advanced(PS3RECOMP_D3D12_FRAME_COUNT)
        endif()
    elseif(WIN32 AND PS3RECOMP_XRD_OPTIMIZE)
        set(PS3RECOMP_D3D12_FRAME_COUNT 3)
    else()
        set(PS3RECOMP_D3D12_FRAME_COUNT 2)
    endif()
    if(NOT PS3RECOMP_D3D12_FRAME_COUNT MATCHES "^[23]$")
        message(FATAL_ERROR "PS3RECOMP_D3D12_FRAME_COUNT must be 2 or 3")
    endif()
    unset(_ps3_feature)
    unset(_ps3_victim_default)
endmacro()

# Shared by the runtime target and the standalone production-header tests.
# Resolve options first; this function never changes their values or ISA flags.
function(ps3recomp_xrd_spu_compile_definitions out)
    set(definitions)
    foreach(pair IN ITEMS
            SPU_HALFWORD:SPU_WIDE_HALFWORD_SHIFTS
            SMALL_DMA:SPU_DMA_SMALL_COPY
            SSE_ESTIMATES:SPU_SSE_ESTIMATES
            AVX2_ESTIMATES:SPU_AVX2_ESTIMATES
            X86_BYTE_MASKS:SPU_X86_BYTE_MASKS
            X86_INTEGER_LANES:SPU_X86_INTEGER_LANES
            SSE_FLOAT_COMPARE:SPU_SSE_FAST_FLOAT_COMPARE
            AVX2_FLOAT_TO_INT:SPU_AVX2_FLOAT_TO_INT
            AVX2_FMA_PACK:SPU_AVX2_FMA_PACK
            AVX2_FLOAT_ADD:SPU_AVX2_FLOAT_ADD
            AVX2_FLOAT_MUL:SPU_AVX2_FLOAT_MUL
            AVX2_INT_TO_FLOAT:SPU_AVX2_INT_TO_FLOAT
            AVX2_FMA_EXTENDED:SPU_AVX2_FMA_EXTENDED
            RESET_SIMD_MATCH:SPU_JOB_RESET_SIMD_MATCH)
        string(REPLACE ":" ";" pair "${pair}")
        list(GET pair 0 option_suffix)
        list(GET pair 1 definition)
        if(PS3RECOMP_XRD664_${option_suffix})
            list(APPEND definitions "${definition}=1")
        endif()
    endforeach()
    set(${out} "${definitions}" PARENT_SCOPE)
endfunction()

# One ISA selector replaces the old AVX2 boolean. LEGACY is a compatibility
# mode, so a cached old -DP5_SPU_AVX2=ON still works unless explicitly replaced.
# The release port has not validated the dual-ISA source transforms.
function(ps3recomp_select_spu_simd allow_auto)
    set(P5_SPU_SIMD "LEGACY" CACHE STRING "Lifted SPU ISA: LEGACY, SSE, AVX2 (AUTO on beta)")
    if(allow_auto)
        set_property(CACHE P5_SPU_SIMD PROPERTY STRINGS LEGACY SSE AVX2 AUTO)
    else()
        set_property(CACHE P5_SPU_SIMD PROPERTY STRINGS LEGACY SSE AVX2)
    endif()
    string(TOUPPER "${P5_SPU_SIMD}" mode)
    if(NOT mode MATCHES "^(LEGACY|SSE|AVX2|AUTO)$")
        message(FATAL_ERROR "Invalid P5_SPU_SIMD: ${P5_SPU_SIMD}")
    endif()
    if(mode STREQUAL "AUTO" AND NOT allow_auto)
        message(FATAL_ERROR "P5_SPU_SIMD=AUTO is not supported by this port")
    endif()
    ps3recomp_optimization_value(P5_SPU_AVX2 OFF)
    if(mode STREQUAL "SSE" OR mode STREQUAL "AUTO")
        set(P5_SPU_AVX2 OFF)
    elseif(mode STREQUAL "AVX2")
        set(P5_SPU_AVX2 ON)
    endif()
    set(P5_SPU_SIMD_MODE "${mode}" PARENT_SCOPE)
    set(P5_SPU_AVX2 "${P5_SPU_AVX2}" PARENT_SCOPE)
endfunction()

# Deliberately separate from performance: tracing must not disappear just
# because the CPU profile is enabled. Apply only to the port's SPU sources.
function(ps3recomp_lifted_ls_probes)
    option(PS3RECOMP_SPU_LS_PROBES "Keep diagnostics in generated SPU quadword LS accesses" ON)
    if(NOT PS3RECOMP_SPU_LS_PROBES)
        foreach(src IN LISTS ARGN)
            set_property(SOURCE "${src}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_LS_PROBES=0)
        endforeach()
    endif()
endfunction()

# Compiler experiment settings are independent advanced overrides, not more
# primary toggles. Do not populate a cache with defaults that would freeze
# the umbrella profile on its next configure.
function(ps3recomp_spu_compiler_options)
    set(default_opt DEFAULT)
    if(PS3RECOMP_OPTIMIZE AND CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        set(default_opt O3)
    endif()
    set(implicit_hot_profile OFF)
    if(default_opt STREQUAL "O3" AND NOT DEFINED P5_SPU_OPT_LEVEL AND NOT DEFINED P5_SPU_HOT_IMAGES)
        set(implicit_hot_profile ON)
    endif()
    foreach(name IN ITEMS P5_SPU_OPT_LEVEL P5_SPU_MTUNE P5_SPU_HOT_IMAGES
                          P5_SPU_PGO P5_SPU_PGO_PROFILE P5_SPU_LTO)
        if(DEFINED CACHE{${name}})
            mark_as_advanced(${name})
        endif()
    endforeach()
    if(NOT DEFINED P5_SPU_OPT_LEVEL)
        set(P5_SPU_OPT_LEVEL "${default_opt}")
    endif()
    if(NOT DEFINED P5_SPU_HOT_IMAGES)
        set(P5_SPU_HOT_IMAGES "A96F7BFC;6E7DE3E6;3459B086;C2810FE1;B60721C9")
    endif()
    if(NOT DEFINED P5_SPU_PGO)
        set(P5_SPU_PGO OFF)
    endif()
    ps3recomp_optimization_value(P5_SPU_LTO OFF)
    foreach(name IN ITEMS P5_SPU_OPT_LEVEL P5_SPU_HOT_IMAGES P5_SPU_PGO P5_SPU_LTO)
        set(${name} "${${name}}" PARENT_SCOPE)
    endforeach()
    # Missing default title images are fine when O3 was implicit. Explicit
    # selections and requested tuning/PGO/LTO still must match real sources.
    if(P5_SPU_MTUNE OR NOT P5_SPU_PGO STREQUAL "OFF" OR P5_SPU_LTO)
        set(implicit_hot_profile OFF)
    endif()
    set(_ps3_implicit_hot_profile "${implicit_hot_profile}" PARENT_SCOPE)
endfunction()
