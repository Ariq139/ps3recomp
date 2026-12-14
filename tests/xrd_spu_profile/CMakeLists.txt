cmake_minimum_required(VERSION 3.20)
# Also usable without configuring the runtime, renderer or a lifted title.
get_filename_component(XRD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(xrd_spu_profile_checks C)
    set(CMAKE_C_STANDARD 17)
    set(CMAKE_C_STANDARD_REQUIRED ON)
    enable_testing()
    include("${XRD_ROOT}/cmake/PS3RecompOptimization.cmake")
    ps3recomp_resolve_runtime_optimizations()
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|x64)$" OR
   NOT CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$" OR MSVC)
    message(STATUS "XRD SPU profile checks require x86-64 GCC or Clang")
    return()
endif()

ps3recomp_xrd_spu_compile_definitions(xrd_definitions)
if(PS3RECOMP_OPTIMIZE)
    list(APPEND xrd_definitions PS3RECOMP_OPTIMIZE=1)
endif()
if(PS3RECOMP_XRD_OPTIMIZE)
    list(APPEND xrd_definitions PS3RECOMP_XRD_OPTIMIZE=1)
endif()

# The launcher is a separate baseline TU, not a target attribute on a
# function in an AVX2 TU. Prevent IPO from moving the ISA-specific body
# across the CPU admission check. Each body uses the actual resolved
# production definitions and includes the production-header guard.
set(xrd_baseline -march=x86-64 -msse2 -mno-ssse3 -mno-sse4.1
    -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-fma -fno-lto)
function(xrd_spu_check name source isa)
    set(body "${name}_body")
    add_library(${body} OBJECT "${XRD_ROOT}/${source}")
    target_include_directories(${body} PRIVATE "${XRD_ROOT}/include" "${XRD_ROOT}/runtime/spu")
    target_compile_definitions(${body} PRIVATE ${xrd_definitions}
        XRD_TEST_ISA=${isa} main=xrd_spu_test_main ${ARGN})
    target_compile_options(${body} PRIVATE ${xrd_baseline}
        -UNDEBUG -fno-fast-math -ffp-contract=off -frounding-math
        -include "${CMAKE_CURRENT_SOURCE_DIR}/profile_gate.h")
    if(isa EQUAL 0)
        target_compile_definitions(${body} PRIVATE SPU_SCALAR_HELPERS=1)
    elseif(isa EQUAL 2)
        target_compile_options(${body} PRIVATE -msse4.1)
    elseif(isa EQUAL 3)
        target_compile_options(${body} PRIVATE -mavx2)
    endif()
    set_target_properties(${body} PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE)
    add_executable(${name} launcher.c $<TARGET_OBJECTS:${body}>)
    target_compile_definitions(${name} PRIVATE XRD_TEST_ISA=${isa})
    target_compile_options(${name} PRIVATE ${xrd_baseline})
    target_link_options(${name} PRIVATE -fno-lto)
    set_target_properties(${name} PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE)
    if(NOT WIN32)
        target_link_libraries(${name} PRIVATE m)
    endif()
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
        ENVIRONMENT "SPU_PAIR_FMA=0")
endfunction()

set(float_test runtime/spu/tests/test_spu_float_rounding_modes.c)
set(estimate_test runtime/spu/tests/test_spu_float_est.c)
set(integer_test runtime/spu/tests/test_spu_int_x86.c)
xrd_spu_check(xrd_spu_float_scalar ${float_test} 0)
xrd_spu_check(xrd_spu_float_sse2 ${float_test} 1)
xrd_spu_check(xrd_spu_float_sse41 ${float_test} 2)
xrd_spu_check(xrd_spu_float_avx2 ${float_test} 3)
xrd_spu_check(xrd_spu_integer_sse41 ${integer_test} 2)
xrd_spu_check(xrd_spu_integer_avx2 ${integer_test} 3)
xrd_spu_check(xrd_spu_estimate_avx2 ${estimate_test} 3)
# Without the SSE estimate option, the existing fixture deliberately skips
# its scalar path. Do not register a vacuous passing SSE test in that case.
if(PS3RECOMP_XRD664_SSE_ESTIMATES)
    xrd_spu_check(xrd_spu_estimate_sse2 ${estimate_test} 1 SPU_REQUIRE_SSE_ESTIMATES=1)
    xrd_spu_check(xrd_spu_estimate_sse41 ${estimate_test} 2 SPU_REQUIRE_SSE_ESTIMATES=1)
endif()

# The extended-input experiment is deliberately not inherited by XRD ON.
# Build this production-wrapper fixture only for an explicit opt-in.
if(PS3RECOMP_XRD664_AVX2_FMA_PACK AND PS3RECOMP_XRD664_AVX2_FMA_EXTENDED)
    xrd_spu_check(xrd_spu_fma_extended_avx2 tests/test_spu_avx2_fma_extended.c 3
        SPU_FMA_EXTENDED_PRODUCTION_WRAPPER=1)
endif()

# Long-list reset cache matching is independently opt-in. Exercise the
# actual resolved runtime definition in both existing x86 ISA variants.
if(PS3RECOMP_XRD664_RESET_SIMD_MATCH)
    xrd_spu_check(xrd_spu_reset_match_sse2 tests/test_spu_job_reset_match.c 1)
    xrd_spu_check(xrd_spu_reset_match_avx2 tests/test_spu_job_reset_match.c 3)
endif()
