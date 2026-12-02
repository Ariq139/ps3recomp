#ifndef PS3RECOMP_PPU_VMX_PERMUTE_H
#define PS3RECOMP_PPU_VMX_PERMUTE_H

#include <stdint.h>
#include <string.h>

/* Select only instructions the compilation target supports; no runtime CPU
 * feature assumption beyond the chosen target. Guest selectors use bits 0-4
 * of each raw byte, not PSHUFB's bit-7 zeroing convention. */
#if defined(PPU_VMX_ENABLE_NATIVE_PERMUTE) && PPU_VMX_ENABLE_NATIVE_PERMUTE && !defined(PPU_VMX_FORCE_SCALAR)
# if defined(__SSSE3__) && !defined(_M_ARM64EC)
#  include <tmmintrin.h>
#  define PPU_VMX_PERMUTE_SSSE3 1
# elif defined(__aarch64__) && defined(__ARM_NEON)
#  include <arm_neon.h>
#  define PPU_VMX_PERMUTE_NEON 1
# endif
#endif

static inline void vmx_vperm(void* dst, const void* av, const void* bv, const void* cv)
{
#if defined(PPU_VMX_PERMUTE_SSSE3)
    __m128i a, b, c;
    memcpy(&a, av, 16); memcpy(&b, bv, 16); memcpy(&c, cv, 16);
    const __m128i sel = _mm_and_si128(c, _mm_set1_epi8(31));
    const __m128i from_b = _mm_cmpgt_epi8(sel, _mm_set1_epi8(15));
    const __m128i result = _mm_or_si128(
        _mm_andnot_si128(from_b, _mm_shuffle_epi8(a, sel)),
        _mm_and_si128(from_b, _mm_shuffle_epi8(b, sel)));
    memcpy(dst, &result, 16);
#elif defined(PPU_VMX_PERMUTE_NEON)
    uint8x16x2_t table;
    uint8x16_t c;
    memcpy(&table.val[0], av, 16); memcpy(&table.val[1], bv, 16);
    memcpy(&c, cv, 16);
    const uint8x16_t result = vqtbl2q_u8(table, vandq_u8(c, vdupq_n_u8(31)));
    memcpy(dst, &result, 16);
#else
    const uint8_t* a = (const uint8_t*)av;
    const uint8_t* b = (const uint8_t*)bv;
    const uint8_t* c = (const uint8_t*)cv;
    uint8_t result[16];
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned sel = c[i] & 31u;
        result[i] = sel < 16 ? a[sel] : b[sel - 16];
    }
    memcpy(dst, result, 16);
#endif
}
#endif
