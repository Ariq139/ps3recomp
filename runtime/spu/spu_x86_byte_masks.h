#ifndef PS3RECOMP_SPU_X86_BYTE_MASKS_H
#define PS3RECOMP_SPU_X86_BYTE_MASKS_H
#include <stdint.h>
#include <tmmintrin.h>
/* Guest byte p occupies host byte p^3. Predecode the bounded register
 * counts once, rather than broadcast, adjust, clamp and endian-map each
 * control at every quadword operation. The final 16 shift counts zero. */
#define SPU_BM_ROT(p,n) ((((p)^3)+(n))&15)^3
#define SPU_BM_LEFT(p,n) ((((p)^3)+(n))<16?((((p)^3)+(n))^3):128)
#define SPU_BM_RIGHT(p,n) (((p)^3)>=(n)?((((p)^3)-(n))^3):128)
#define SPU_BM_ROW(F,n) {F(0,n),F(1,n),F(2,n),F(3,n),F(4,n),F(5,n),F(6,n),F(7,n),F(8,n),F(9,n),F(10,n),F(11,n),F(12,n),F(13,n),F(14,n),F(15,n)}
#define SPU_BM_16(F,b) SPU_BM_ROW(F,(b)+0),SPU_BM_ROW(F,(b)+1),SPU_BM_ROW(F,(b)+2),SPU_BM_ROW(F,(b)+3),SPU_BM_ROW(F,(b)+4),SPU_BM_ROW(F,(b)+5),SPU_BM_ROW(F,(b)+6),SPU_BM_ROW(F,(b)+7),SPU_BM_ROW(F,(b)+8),SPU_BM_ROW(F,(b)+9),SPU_BM_ROW(F,(b)+10),SPU_BM_ROW(F,(b)+11),SPU_BM_ROW(F,(b)+12),SPU_BM_ROW(F,(b)+13),SPU_BM_ROW(F,(b)+14),SPU_BM_ROW(F,(b)+15)
static const uint8_t spu_bm_rot[16][16] = { SPU_BM_16(SPU_BM_ROT,0) };
static const uint8_t spu_bm_left[32][16] = { SPU_BM_16(SPU_BM_LEFT,0), SPU_BM_16(SPU_BM_LEFT,16) };
static const uint8_t spu_bm_right[32][16] = { SPU_BM_16(SPU_BM_RIGHT,0), SPU_BM_16(SPU_BM_RIGHT,16) };
#undef SPU_BM_16
#undef SPU_BM_ROW
#undef SPU_BM_RIGHT
#undef SPU_BM_LEFT
#undef SPU_BM_ROT
static inline __m128i spu_bm_rotate(__m128i v,uint32_t count)
{
    return _mm_shuffle_epi8(v,_mm_loadu_si128((const __m128i*)spu_bm_rot[count&15u]));
}
static inline __m128i spu_bm_shift_left(__m128i v,uint32_t count)
{
    return _mm_shuffle_epi8(v,_mm_loadu_si128((const __m128i*)spu_bm_left[count&31u]));
}
static inline __m128i spu_bm_shift_right(__m128i v,uint32_t count)
{
    return _mm_shuffle_epi8(v,_mm_loadu_si128((const __m128i*)spu_bm_right[count&31u]));
}
#endif
