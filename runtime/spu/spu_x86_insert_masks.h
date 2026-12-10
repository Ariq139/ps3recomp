#ifndef PS3RECOMP_SPU_X86_INSERT_MASKS_H
#define PS3RECOMP_SPU_X86_INSERT_MASKS_H
#include <stdint.h>
#include <emmintrin.h>

/* Architectural insertion controls are independent of the address except
 * its low four bits (aligned down to the operand width). Keep the control
 * in the usual per-word host byte order. There are only 16+8+4+2 cases. */
#define SPU_INSERT_BYTE(p,w,n) (((p)^3)>=(n) && ((p)^3)<(n)+(w) ? \
    ((w)<4?4-(w):0)+((p)^3)-(n) : 16+((p)^3))
#define SPU_INSERT_ROW(w,n) {SPU_INSERT_BYTE(0,w,n),SPU_INSERT_BYTE(1,w,n),SPU_INSERT_BYTE(2,w,n),SPU_INSERT_BYTE(3,w,n),SPU_INSERT_BYTE(4,w,n),SPU_INSERT_BYTE(5,w,n),SPU_INSERT_BYTE(6,w,n),SPU_INSERT_BYTE(7,w,n),SPU_INSERT_BYTE(8,w,n),SPU_INSERT_BYTE(9,w,n),SPU_INSERT_BYTE(10,w,n),SPU_INSERT_BYTE(11,w,n),SPU_INSERT_BYTE(12,w,n),SPU_INSERT_BYTE(13,w,n),SPU_INSERT_BYTE(14,w,n),SPU_INSERT_BYTE(15,w,n)}
static const uint8_t spu_insert_byte[16][16] = {
    SPU_INSERT_ROW(1,0),SPU_INSERT_ROW(1,1),SPU_INSERT_ROW(1,2),SPU_INSERT_ROW(1,3),
    SPU_INSERT_ROW(1,4),SPU_INSERT_ROW(1,5),SPU_INSERT_ROW(1,6),SPU_INSERT_ROW(1,7),
    SPU_INSERT_ROW(1,8),SPU_INSERT_ROW(1,9),SPU_INSERT_ROW(1,10),SPU_INSERT_ROW(1,11),
    SPU_INSERT_ROW(1,12),SPU_INSERT_ROW(1,13),SPU_INSERT_ROW(1,14),SPU_INSERT_ROW(1,15)
};
static const uint8_t spu_insert_half[8][16] = {
    SPU_INSERT_ROW(2,0),SPU_INSERT_ROW(2,2),SPU_INSERT_ROW(2,4),SPU_INSERT_ROW(2,6),
    SPU_INSERT_ROW(2,8),SPU_INSERT_ROW(2,10),SPU_INSERT_ROW(2,12),SPU_INSERT_ROW(2,14)
};
static const uint8_t spu_insert_word[4][16] = {
    SPU_INSERT_ROW(4,0),SPU_INSERT_ROW(4,4),SPU_INSERT_ROW(4,8),SPU_INSERT_ROW(4,12)
};
static const uint8_t spu_insert_dword[2][16] = {SPU_INSERT_ROW(8,0),SPU_INSERT_ROW(8,8)};
#undef SPU_INSERT_ROW
#undef SPU_INSERT_BYTE
static inline __m128i spu_insert_mask(uint32_t address, unsigned width)
{
    const unsigned low = address & 15u;
    const uint8_t* p;
    switch(width) {
    case 1: p = spu_insert_byte[low]; break;
    case 2: p = spu_insert_half[low >> 1]; break;
    case 4: p = spu_insert_word[low >> 2]; break;
    default: p = spu_insert_dword[low >> 3]; break; /* width == 8 */
    }
    return _mm_loadu_si128((const __m128i*)p);
}
#endif
