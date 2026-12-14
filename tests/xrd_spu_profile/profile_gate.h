/* Force-included by the integrated fixture only. Inspect actual helper
 * include guards after the production header chooses its ISA paths. */
#ifndef XRD_SPU_PROFILE_GATE_H
#define XRD_SPU_PROFILE_GATE_H
#include "spu_helpers.h"
#if !defined(XRD_TEST_ISA) || XRD_TEST_ISA < 0 || XRD_TEST_ISA > 3
#error "missing ISA selection"
#endif
#if (XRD_TEST_ISA == 0) != defined(SPU_SCALAR_HELPERS)
#error "unexpected scalar selection"
#endif
#if (XRD_TEST_ISA >= 2) != defined(__SSE4_1__) || (XRD_TEST_ISA == 3) != defined(__AVX2__)
#error "unexpected compiler ISA selection"
#endif
#if (XRD_TEST_ISA >= 2) != SPU_X86
#error "unexpected SPU_X86 selection"
#endif
#if (XRD_TEST_ISA != 0 && SPU_SSE_FAST_FLOAT_COMPARE) != defined(PS3RECOMP_SPU_SSE_FLOAT_COMPARE_H)
#error "unexpected SSE float comparison selection"
#endif
#if (XRD_TEST_ISA == 1 || XRD_TEST_ISA == 2) && SPU_SSE_ESTIMATES
#ifndef PS3RECOMP_SPU_SSE_ESTIMATES_H
#error "SSE estimate path not selected"
#endif
#elif defined(PS3RECOMP_SPU_SSE_ESTIMATES_H)
#error "unexpected SSE estimate selection"
#endif
#if (XRD_TEST_ISA >= 2 && SPU_X86_BYTE_MASKS) != defined(PS3RECOMP_SPU_X86_BYTE_MASKS_H) || \
    (XRD_TEST_ISA >= 2 && SPU_X86_BYTE_MASKS) != defined(PS3RECOMP_SPU_X86_INSERT_MASKS_H)
#error "unexpected x86 byte or insertion mask selection"
#endif
#if (XRD_TEST_ISA >= 2 && SPU_X86_INTEGER_LANES) != defined(PS3RECOMP_SPU_X86_INTEGER_LANES_H) || \
    (XRD_TEST_ISA >= 2 && SPU_X86_INTEGER_LANES) != defined(PS3RECOMP_SPU_X86_BIT_MASKS_H) || \
    (XRD_TEST_ISA >= 2 && SPU_X86_INTEGER_LANES) != defined(PS3RECOMP_SPU_X86_INTEGER_MISC_H)
#error "unexpected x86 integer lane selection"
#endif
#if (XRD_TEST_ISA == 3 && SPU_AVX2_ESTIMATES) != defined(PS3RECOMP_SPU_AVX2_ESTIMATES_H)
#error "unexpected AVX2 estimate selection"
#endif
#if (XRD_TEST_ISA == 3 && SPU_AVX2_FLOAT_ADD) != defined(PS3RECOMP_SPU_AVX2_FLOAT_ADD_H)
#error "unexpected AVX2 add selection"
#endif
#if (XRD_TEST_ISA == 3 && SPU_AVX2_FLOAT_MUL) != defined(PS3RECOMP_SPU_AVX2_FLOAT_MUL_H)
#error "unexpected AVX2 multiply selection"
#endif
#if (XRD_TEST_ISA == 3 && SPU_AVX2_FMA_PACK) != defined(PS3RECOMP_SPU_AVX2_FLOAT_PACK_H)
#error "unexpected AVX2 FMA pack selection"
#endif
#if (XRD_TEST_ISA == 3 && SPU_AVX2_FMA_PACK && SPU_AVX2_FMA_EXTENDED) != defined(PS3RECOMP_SPU_AVX2_FMA_EXTENDED_H)
#error "unexpected AVX2 extended FMA selection"
#endif
#if (XRD_TEST_ISA == 3 && SPU_AVX2_FLOAT_TO_INT) != defined(PS3RECOMP_SPU_AVX2_FLOAT_TO_INT_H)
#error "unexpected AVX2 float to int selection"
#endif
#if (XRD_TEST_ISA == 3 && SPU_AVX2_INT_TO_FLOAT) != defined(PS3RECOMP_SPU_AVX2_INT_TO_FLOAT_H)
#error "unexpected AVX2 int to float selection"
#endif
#endif
