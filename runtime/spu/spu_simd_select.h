#ifndef PS3RECOMP_SPU_SIMD_SELECT_H
#define PS3RECOMP_SPU_SIMD_SELECT_H
#ifdef __cplusplus
extern "C" {
#endif
/* Returns zero unless CPU AVX2 and OS YMM-state support are both established.
 * Mode is selected once, before calling any renamed lifted AVX2 function. */
int ps3_spu_has_avx2(void);
int ps3_spu_use_avx2(void);
#ifdef __cplusplus
}
#endif
#endif
