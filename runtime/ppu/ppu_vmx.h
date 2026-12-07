/* ppu_vmx.h -- exact VMX (AltiVec) semantics for lifted PPU code.
 *
 * Vector registers are held big-endian (byte 0 = the most significant byte,
 * element 0 = the leftmost element), exactly as lvx loads them. Every helper
 * computes into a temporary first, so the destination may alias any source.
 *
 * Semantics follow PowerISA 2.02 VMX as RPCS3's PPU interpreter implements it
 * with its accuracy options on (the oracle of tests/conformance/ppu):
 *   - saturating ops OR the SAT bit (VSCR 0x00000001) into *vscr;
 *   - VSCR[NJ] (0x00010000) flushes denormal float inputs and results to zero;
 *   - a NaN operand propagates (A, then B, then C) with its quiet bit set; a NaN
 *     produced from non-NaN operands is the default QNaN 0x7FC00000.
 * Each helper is the whole instruction, so the lifter emits one call per op.
 */
#ifndef PPU_VMX_H
#define PPU_VMX_H

#include <stdint.h>
#include <string.h>
#include <math.h>
#include "ppu_vmx_permute.h"

/* Retain the reference implementation by default until the native path
 * has been validated for a target. SSE2 is baseline on x86-64. */
#if defined(PPU_VMX_ENABLE_SSE2) && PPU_VMX_ENABLE_SSE2 && \
    !defined(PPU_VMX_FORCE_SCALAR) && !defined(_M_ARM64EC) && \
    (defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
# include <emmintrin.h>
# define VMX_USE_SSE2 1
#else
# define VMX_USE_SSE2 0
#endif


#if VMX_USE_SSE2 && defined(PPU_VMX_WIDE_FP) && PPU_VMX_WIDE_FP
# if defined(__FMA__)
#  include <immintrin.h>
# endif
# define VMX_WIDE_FP 1
#else
# define VMX_WIDE_FP 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VMX_SAT 0x00000001u
#define VMX_NJ  0x00010000u
#define VMX_INL static inline

/* ---- element access (big-endian) ---- */
VMX_INL uint16_t vmx_h(const uint8_t* v, int i) { return (uint16_t)(v[2 * i] << 8 | v[2 * i + 1]); }
VMX_INL uint32_t vmx_w(const uint8_t* v, int i) {
    return (uint32_t)v[4 * i] << 24 | (uint32_t)v[4 * i + 1] << 16 | (uint32_t)v[4 * i + 2] << 8 | v[4 * i + 3];
}
VMX_INL void vmx_sh(uint8_t* v, int i, uint16_t x) { v[2 * i] = (uint8_t)(x >> 8); v[2 * i + 1] = (uint8_t)x; }
VMX_INL void vmx_sw(uint8_t* v, int i, uint32_t x) {
    v[4 * i] = (uint8_t)(x >> 24); v[4 * i + 1] = (uint8_t)(x >> 16); v[4 * i + 2] = (uint8_t)(x >> 8); v[4 * i + 3] = (uint8_t)x;
}
VMX_INL float    vmx_f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
VMX_INL uint32_t vmx_u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

#define VMX_D  void* d_
#define VMX_A  const void* a_
#define VMX_B  const void* b_
#define VMX_C  const void* c_
#define VMX_ARGS_PREP const uint8_t* a = (const uint8_t*)a_; (void)a; \
    const uint8_t* b = (const uint8_t*)b_; (void)b; uint8_t r[16]
#define VMX_OUT memcpy(d_, r, 16)

#if VMX_USE_SSE2
/* memcpy accepts unaligned and aliased byte storage without imposing a
 * native-vector effective type. Load both inputs before storing the result. */
VMX_INL __m128i vmx_x86_load(const void* p) {
    __m128i x; memcpy(&x, p, 16); return x;
}
VMX_INL void vmx_x86_store(void* p, __m128i x) { memcpy(p, &x, 16); }
VMX_INL __m128i vmx_x86_swap16(__m128i x) {
    return _mm_or_si128(_mm_slli_epi16(x, 8), _mm_srli_epi16(x, 8));
}
VMX_INL __m128i vmx_x86_swap32(__m128i x) {
    x = vmx_x86_swap16(x);
    return _mm_or_si128(_mm_slli_epi32(x, 16), _mm_srli_epi32(x, 16));
}
VMX_INL __m128i vmx_x86_bytes(__m128i x) { return x; }

/* A saturating result differs from the modular result exactly when at least
 * one lane saturated. The guest VSCR SAT bit is sticky. */
#define VMX_X86_SAT(name, convert, satop, modop) \
VMX_INL void name(VMX_D, VMX_A, VMX_B, uint32_t* vscr) { \
    const __m128i x = convert(vmx_x86_load(a_)), y = convert(vmx_x86_load(b_)); \
    const __m128i r = satop(x, y); \
    if (_mm_movemask_epi8(_mm_cmpeq_epi8(r, modop(x, y))) != 0xffff) *vscr |= VMX_SAT; \
    vmx_x86_store(d_, convert(r)); \
}
#endif

/* ---- saturation ---- */
VMX_INL int32_t vmx_sat_s(int64_t x, int64_t lo, int64_t hi, uint32_t* vscr) {
    if (x < lo) { *vscr |= VMX_SAT; return (int32_t)lo; }
    if (x > hi) { *vscr |= VMX_SAT; return (int32_t)hi; }
    return (int32_t)x;
}
VMX_INL uint32_t vmx_sat_u(int64_t x, int64_t hi, uint32_t* vscr) {
    if (x < 0) { *vscr |= VMX_SAT; return 0; }
    if (x > hi) { *vscr |= VMX_SAT; return (uint32_t)hi; }
    return (uint32_t)x;
}

/* ---- float helpers ---- */
VMX_INL uint32_t vmx_flush(uint32_t x, uint32_t vscr) {
    return ((vscr & VMX_NJ) && (x & 0x7F800000u) == 0) ? (x & 0x80000000u) : x;
}
VMX_INL int vmx_isnan(uint32_t x) { return (x & 0x7FFFFFFFu) > 0x7F800000u; }
VMX_INL uint32_t vmx_fix(uint32_t r) { return vmx_isnan(r) ? 0x7FC00000u : r; }
/* NaN precedence: A, B (quieted), else the fixed result */
VMX_INL uint32_t vmx_vnan2(uint32_t r, uint32_t a, uint32_t b) {
    if (vmx_isnan(a)) return a | 0x7FC00000u;
    if (vmx_isnan(b)) return b | 0x7FC00000u;
    return vmx_fix(r);
}
VMX_INL uint32_t vmx_vnan1(uint32_t r, uint32_t b) {
    if (vmx_isnan(b)) return b | 0x7FC00000u;
    return vmx_fix(r);
}

/* ======================================================================
 * integer element-wise
 * ==================================================================== */

#define VMX_BIN(name, cnt, get, set, expr) \
VMX_INL void name(VMX_D, VMX_A, VMX_B) { VMX_ARGS_PREP; \
    for (int i = 0; i < cnt; i++) { uint64_t x = get(a, i), y = get(b, i); (void)x; (void)y; set(r, i, expr); } VMX_OUT; }
VMX_INL uint8_t vmx_b(const uint8_t* v, int i) { return v[i]; }
VMX_INL void vmx_sb(uint8_t* v, int i, uint8_t x) { v[i] = x; }

/* rotates / shifts: count from the low bits of the matching element of B */
VMX_BIN(vmx_vrlb, 16, vmx_b, vmx_sb, (uint8_t)((x << (y & 7)) | (x >> ((8 - (y & 7)) & 7))))
VMX_BIN(vmx_vrlh, 8, vmx_h, vmx_sh, (uint16_t)((x << (y & 15)) | (x >> ((16 - (y & 15)) & 15))))
VMX_BIN(vmx_vrlw, 4, vmx_w, vmx_sw, (uint32_t)((x << (y & 31)) | (x >> ((32 - (y & 31)) & 31))))
VMX_BIN(vmx_vslb, 16, vmx_b, vmx_sb, (uint8_t)(x << (y & 7)))
VMX_BIN(vmx_vslh, 8, vmx_h, vmx_sh, (uint16_t)(x << (y & 15)))
VMX_BIN(vmx_vslw, 4, vmx_w, vmx_sw, (uint32_t)(x << (y & 31)))
VMX_BIN(vmx_vsrb, 16, vmx_b, vmx_sb, (uint8_t)(x >> (y & 7)))
VMX_BIN(vmx_vsrh, 8, vmx_h, vmx_sh, (uint16_t)(x >> (y & 15)))
VMX_BIN(vmx_vsrw, 4, vmx_w, vmx_sw, (uint32_t)(x >> (y & 31)))
VMX_BIN(vmx_vsrab, 16, vmx_b, vmx_sb, (uint8_t)((int8_t)x >> (y & 7)))
VMX_BIN(vmx_vsrah, 8, vmx_h, vmx_sh, (uint16_t)((int16_t)x >> (y & 15)))
VMX_BIN(vmx_vsraw, 4, vmx_w, vmx_sw, (uint32_t)((int32_t)x >> (y & 31)))

/* averages: (a + b + 1) >> 1 without overflow */
VMX_BIN(vmx_vavgub, 16, vmx_b, vmx_sb, (uint8_t)((x + y + 1) >> 1))
VMX_BIN(vmx_vavguh, 8, vmx_h, vmx_sh, (uint16_t)((x + y + 1) >> 1))
VMX_BIN(vmx_vavguw, 4, vmx_w, vmx_sw, (uint32_t)((x + y + 1) >> 1))
VMX_BIN(vmx_vavgsb, 16, vmx_b, vmx_sb, (uint8_t)(((int64_t)(int8_t)x + (int8_t)y + 1) >> 1))
VMX_BIN(vmx_vavgsh, 8, vmx_h, vmx_sh, (uint16_t)(((int64_t)(int16_t)x + (int16_t)y + 1) >> 1))
VMX_BIN(vmx_vavgsw, 4, vmx_w, vmx_sw, (uint32_t)(((int64_t)(int32_t)x + (int32_t)y + 1) >> 1))

/* carry / borrow out */
VMX_BIN(vmx_vaddcuw, 4, vmx_w, vmx_sw, (uint32_t)((x + y) >> 32))
VMX_BIN(vmx_vsubcuw, 4, vmx_w, vmx_sw, (uint32_t)(x >= y))

/* saturating add / sub */
#define VMX_SATOP(name, cnt, get, set, expr) \
VMX_INL void name(VMX_D, VMX_A, VMX_B, uint32_t* vscr) { VMX_ARGS_PREP; \
    for (int i = 0; i < cnt; i++) { uint64_t x = get(a, i), y = get(b, i); set(r, i, expr); } VMX_OUT; }
#if VMX_USE_SSE2
VMX_X86_SAT(vmx_vaddubs, vmx_x86_bytes, _mm_adds_epu8, _mm_add_epi8)
#else
VMX_SATOP(vmx_vaddubs, 16, vmx_b, vmx_sb, (uint8_t)vmx_sat_u((int64_t)x + (int64_t)y, 0xFF, vscr))
#endif
#if VMX_USE_SSE2
VMX_X86_SAT(vmx_vadduhs, vmx_x86_swap16, _mm_adds_epu16, _mm_add_epi16)
#else
VMX_SATOP(vmx_vadduhs, 8, vmx_h, vmx_sh, (uint16_t)vmx_sat_u((int64_t)x + (int64_t)y, 0xFFFF, vscr))
#endif
VMX_SATOP(vmx_vadduws, 4, vmx_w, vmx_sw, (uint32_t)vmx_sat_u((int64_t)x + (int64_t)y, 0xFFFFFFFFll, vscr))
#if VMX_USE_SSE2
VMX_X86_SAT(vmx_vaddsbs, vmx_x86_bytes, _mm_adds_epi8, _mm_add_epi8)
#else
VMX_SATOP(vmx_vaddsbs, 16, vmx_b, vmx_sb, (uint8_t)vmx_sat_s((int64_t)(int8_t)x + (int8_t)y, -128, 127, vscr))
#endif
#if VMX_USE_SSE2
VMX_X86_SAT(vmx_vaddshs, vmx_x86_swap16, _mm_adds_epi16, _mm_add_epi16)
#else
VMX_SATOP(vmx_vaddshs, 8, vmx_h, vmx_sh, (uint16_t)vmx_sat_s((int64_t)(int16_t)x + (int16_t)y, -32768, 32767, vscr))
#endif
VMX_SATOP(vmx_vaddsws, 4, vmx_w, vmx_sw, (uint32_t)vmx_sat_s((int64_t)(int32_t)x + (int32_t)y, INT32_MIN, INT32_MAX, vscr))
#if VMX_USE_SSE2
VMX_X86_SAT(vmx_vsububs, vmx_x86_bytes, _mm_subs_epu8, _mm_sub_epi8)
#else
VMX_SATOP(vmx_vsububs, 16, vmx_b, vmx_sb, (uint8_t)vmx_sat_u((int64_t)x - (int64_t)y, 0xFF, vscr))
#endif
#if VMX_USE_SSE2
VMX_X86_SAT(vmx_vsubuhs, vmx_x86_swap16, _mm_subs_epu16, _mm_sub_epi16)
#else
VMX_SATOP(vmx_vsubuhs, 8, vmx_h, vmx_sh, (uint16_t)vmx_sat_u((int64_t)x - (int64_t)y, 0xFFFF, vscr))
#endif
VMX_SATOP(vmx_vsubuws, 4, vmx_w, vmx_sw, (uint32_t)vmx_sat_u((int64_t)x - (int64_t)y, 0xFFFFFFFFll, vscr))
#if VMX_USE_SSE2
VMX_X86_SAT(vmx_vsubsbs, vmx_x86_bytes, _mm_subs_epi8, _mm_sub_epi8)
#else
VMX_SATOP(vmx_vsubsbs, 16, vmx_b, vmx_sb, (uint8_t)vmx_sat_s((int64_t)(int8_t)x - (int8_t)y, -128, 127, vscr))
#endif
#if VMX_USE_SSE2
VMX_X86_SAT(vmx_vsubshs, vmx_x86_swap16, _mm_subs_epi16, _mm_sub_epi16)
#else
VMX_SATOP(vmx_vsubshs, 8, vmx_h, vmx_sh, (uint16_t)vmx_sat_s((int64_t)(int16_t)x - (int16_t)y, -32768, 32767, vscr))
#endif
VMX_SATOP(vmx_vsubsws, 4, vmx_w, vmx_sw, (uint32_t)vmx_sat_s((int64_t)(int32_t)x - (int32_t)y, INT32_MIN, INT32_MAX, vscr))

/* even / odd multiplies: element i of the result is the product of source
 * element 2i (even) or 2i+1 (odd), big-endian numbering */
#define VMX_MUL(name, n, get, set, cast, par) \
VMX_INL void name(VMX_D, VMX_A, VMX_B) { VMX_ARGS_PREP; \
    for (int i = 0; i < n; i++) { int64_t x = (cast)get(a, 2 * i + par), y = (cast)get(b, 2 * i + par); set(r, i, x * y); } VMX_OUT; }
VMX_MUL(vmx_vmuleub, 8, vmx_b, vmx_sh, uint8_t, 0)
VMX_MUL(vmx_vmuloub, 8, vmx_b, vmx_sh, uint8_t, 1)
VMX_MUL(vmx_vmulesb, 8, vmx_b, vmx_sh, int8_t, 0)
VMX_MUL(vmx_vmulosb, 8, vmx_b, vmx_sh, int8_t, 1)
VMX_MUL(vmx_vmuleuh, 4, vmx_h, vmx_sw, uint16_t, 0)
VMX_MUL(vmx_vmulouh, 4, vmx_h, vmx_sw, uint16_t, 1)
VMX_MUL(vmx_vmulesh, 4, vmx_h, vmx_sw, int16_t, 0)
VMX_MUL(vmx_vmulosh, 4, vmx_h, vmx_sw, int16_t, 1)

/* ---- multiply-add / multiply-sum (VA-form) ---- */
#if VMX_USE_SSE2
/* Widen before shifting and adding: -32768 * -32768 >> 15 is +32768,
 * which must not be prematurely saturated before the signed addend. */
VMX_INL void vmx_x86_hadd_sat(VMX_D, VMX_A, VMX_B, VMX_C, uint32_t* vscr, int round) {
    const __m128i a=vmx_x86_swap16(vmx_x86_load(a_));
    const __m128i b=vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i c=vmx_x86_swap16(vmx_x86_load(c_));
    const __m128i lo=_mm_mullo_epi16(a,b), hi=_mm_mulhi_epi16(a,b);
    const __m128i bias=_mm_set1_epi32(round ? 0x4000 : 0);
    const __m128i sign=_mm_srai_epi16(c,15);
    const __m128i x=_mm_add_epi32(_mm_srai_epi32(_mm_add_epi32(_mm_unpacklo_epi16(lo,hi),bias),15),
                                 _mm_unpacklo_epi16(c,sign));
    const __m128i y=_mm_add_epi32(_mm_srai_epi32(_mm_add_epi32(_mm_unpackhi_epi16(lo,hi),bias),15),
                                 _mm_unpackhi_epi16(c,sign));
    const __m128i r=_mm_packs_epi32(x,y);
    const __m128i rs=_mm_srai_epi16(r,15);
    const __m128i same=_mm_and_si128(_mm_cmpeq_epi32(x,_mm_unpacklo_epi16(r,rs)),
                                     _mm_cmpeq_epi32(y,_mm_unpackhi_epi16(r,rs)));
    if(_mm_movemask_epi8(same)!=0xffff) *vscr|=VMX_SAT;
    vmx_x86_store(d_,vmx_x86_swap16(r));
}
VMX_INL void vmx_vmhaddshs(VMX_D, VMX_A, VMX_B, VMX_C,uint32_t* vscr) {
    vmx_x86_hadd_sat(d_,a_,b_,c_,vscr,0);
}
VMX_INL void vmx_vmhraddshs(VMX_D, VMX_A, VMX_B, VMX_C,uint32_t* vscr) {
    vmx_x86_hadd_sat(d_,a_,b_,c_,vscr,1);
}
#else
VMX_INL void vmx_vmhaddshs(VMX_D, VMX_A, VMX_B, VMX_C, uint32_t* vscr) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 8; i++) {
        int64_t p = ((int64_t)(int16_t)vmx_h(a, i) * (int16_t)vmx_h(b, i)) >> 15;
        vmx_sh(r, i, (uint16_t)vmx_sat_s(p + (int16_t)vmx_h(c, i), -32768, 32767, vscr));
    } VMX_OUT; }
VMX_INL void vmx_vmhraddshs(VMX_D, VMX_A, VMX_B, VMX_C, uint32_t* vscr) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 8; i++) {
        int64_t p = ((int64_t)(int16_t)vmx_h(a, i) * (int16_t)vmx_h(b, i) + 0x4000) >> 15;
        vmx_sh(r, i, (uint16_t)vmx_sat_s(p + (int16_t)vmx_h(c, i), -32768, 32767, vscr));
    } VMX_OUT; }
#endif
#if VMX_USE_SSE2
/* Sum neighboring 32-bit products modulo 2^32, keeping guest lane order. */
VMX_INL __m128i vmx_x86_sum_pairs(__m128i lo, __m128i hi) {
    lo = _mm_add_epi32(lo, _mm_shuffle_epi32(lo, _MM_SHUFFLE(2,3,0,1)));
    hi = _mm_add_epi32(hi, _mm_shuffle_epi32(hi, _MM_SHUFFLE(2,3,0,1)));
    return _mm_unpacklo_epi64(_mm_shuffle_epi32(lo, _MM_SHUFFLE(2,0,2,0)),
                              _mm_shuffle_epi32(hi, _MM_SHUFFLE(2,0,2,0)));
}
VMX_INL void vmx_vmladduhm(VMX_D, VMX_A, VMX_B, VMX_C) {
    const __m128i a = vmx_x86_swap16(vmx_x86_load(a_));
    const __m128i b = vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i c = vmx_x86_swap16(vmx_x86_load(c_));
    vmx_x86_store(d_, vmx_x86_swap16(_mm_add_epi16(_mm_mullo_epi16(a,b),c)));
}
VMX_INL __m128i vmx_x86_msum_bytes(const void* a_, const void* b_, int signed_a) {
    const __m128i a = vmx_x86_load(a_), b = vmx_x86_load(b_);
    const __m128i z = _mm_setzero_si128();
    const __m128i sign = signed_a ? _mm_cmpgt_epi8(z,a) : z;
    const __m128i lo = _mm_madd_epi16(_mm_unpacklo_epi8(a,sign), _mm_unpacklo_epi8(b,z));
    const __m128i hi = _mm_madd_epi16(_mm_unpackhi_epi8(a,sign), _mm_unpackhi_epi8(b,z));
    return vmx_x86_sum_pairs(lo,hi);
}
VMX_INL void vmx_vmsumubm(VMX_D, VMX_A, VMX_B, VMX_C) {
    const __m128i c = vmx_x86_swap32(vmx_x86_load(c_));
    vmx_x86_store(d_, vmx_x86_swap32(_mm_add_epi32(vmx_x86_msum_bytes(a_,b_,0),c)));
}
VMX_INL void vmx_vmsummbm(VMX_D, VMX_A, VMX_B, VMX_C) {
    const __m128i c = vmx_x86_swap32(vmx_x86_load(c_));
    vmx_x86_store(d_, vmx_x86_swap32(_mm_add_epi32(vmx_x86_msum_bytes(a_,b_,1),c)));
}
VMX_INL void vmx_vmsumuhm(VMX_D, VMX_A, VMX_B, VMX_C) {
    const __m128i a = vmx_x86_swap16(vmx_x86_load(a_));
    const __m128i b = vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i c = vmx_x86_swap32(vmx_x86_load(c_));
    const __m128i lo = _mm_mullo_epi16(a,b), hi = _mm_mulhi_epu16(a,b);
    const __m128i sums = vmx_x86_sum_pairs(_mm_unpacklo_epi16(lo,hi),_mm_unpackhi_epi16(lo,hi));
    vmx_x86_store(d_, vmx_x86_swap32(_mm_add_epi32(sums,c)));
}
#else
VMX_INL void vmx_vmladduhm(VMX_D, VMX_A, VMX_B, VMX_C) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 8; i++) vmx_sh(r, i, (uint16_t)((uint32_t)vmx_h(a, i) * vmx_h(b, i) + vmx_h(c, i))); VMX_OUT; }
VMX_INL void vmx_vmsumubm(VMX_D, VMX_A, VMX_B, VMX_C) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 4; i++) { uint32_t s = vmx_w(c, i);
        for (int j = 0; j < 4; j++) s += (uint32_t)a[4 * i + j] * b[4 * i + j];
        vmx_sw(r, i, s); } VMX_OUT; }
VMX_INL void vmx_vmsummbm(VMX_D, VMX_A, VMX_B, VMX_C) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 4; i++) { uint32_t s = vmx_w(c, i);
        for (int j = 0; j < 4; j++) s += (uint32_t)((int32_t)(int8_t)a[4 * i + j] * (int32_t)b[4 * i + j]);
        vmx_sw(r, i, s); } VMX_OUT; }
VMX_INL void vmx_vmsumuhm(VMX_D, VMX_A, VMX_B, VMX_C) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 4; i++) vmx_sw(r, i, vmx_w(c, i) + (uint32_t)vmx_h(a, 2 * i) * vmx_h(b, 2 * i)
                                                        + (uint32_t)vmx_h(a, 2 * i + 1) * vmx_h(b, 2 * i + 1));
    VMX_OUT; }
#endif
#if VMX_USE_SSE2
VMX_INL __m128i vmx_x86_cmpgt_u32(__m128i a,__m128i b) {
    const __m128i sign=_mm_set1_epi32((int32_t)0x80000000u);
    return _mm_cmpgt_epi32(_mm_xor_si128(a,sign),_mm_xor_si128(b,sign));
}
VMX_INL void vmx_vmsumuhs(VMX_D, VMX_A, VMX_B, VMX_C,uint32_t* vscr) {
    const __m128i a=vmx_x86_swap16(vmx_x86_load(a_));
    const __m128i b=vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i c=vmx_x86_swap32(vmx_x86_load(c_));
    const __m128i low=_mm_mullo_epi16(a,b), high=_mm_mulhi_epu16(a,b);
    const __m128i lo=_mm_unpacklo_epi16(low,high), hi=_mm_unpackhi_epi16(low,high);
    const __m128i even=_mm_unpacklo_epi64(_mm_shuffle_epi32(lo,_MM_SHUFFLE(2,0,2,0)),
                                         _mm_shuffle_epi32(hi,_MM_SHUFFLE(2,0,2,0)));
    const __m128i odd=_mm_unpacklo_epi64(_mm_shuffle_epi32(lo,_MM_SHUFFLE(3,1,3,1)),
                                        _mm_shuffle_epi32(hi,_MM_SHUFFLE(3,1,3,1)));
    const __m128i pair=_mm_add_epi32(even,odd);
    const __m128i total=_mm_add_epi32(pair,c);
    /* Either carry proves saturation of the exact unsigned 34-bit sum. */
    const __m128i sat=_mm_or_si128(vmx_x86_cmpgt_u32(even,pair),vmx_x86_cmpgt_u32(pair,total));
    if(_mm_movemask_epi8(sat)) *vscr|=VMX_SAT;
    vmx_x86_store(d_,vmx_x86_swap32(_mm_or_si128(total,sat)));
}
#else
VMX_INL void vmx_vmsumuhs(VMX_D, VMX_A, VMX_B, VMX_C, uint32_t* vscr) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 4; i++) {
        int64_t s = (int64_t)vmx_w(c, i) + (int64_t)vmx_h(a, 2 * i) * vmx_h(b, 2 * i)
                  + (int64_t)vmx_h(a, 2 * i + 1) * vmx_h(b, 2 * i + 1);
        vmx_sw(r, i, vmx_sat_u(s, 0xFFFFFFFFll, vscr)); } VMX_OUT; }
#endif
VMX_INL void vmx_vmsumshm(VMX_D, VMX_A, VMX_B, VMX_C) {
#if VMX_USE_SSE2
    const __m128i a = vmx_x86_swap16(vmx_x86_load(a_));
    const __m128i b = vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i c = vmx_x86_swap32(vmx_x86_load(c_));
    /* PMADDWD's exceptional +2^31 sum is exactly the required modular bits. */
    vmx_x86_store(d_, vmx_x86_swap32(_mm_add_epi32(_mm_madd_epi16(a,b),c)));
#else
    VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 4; i++) vmx_sw(r, i, vmx_w(c, i)
        + (uint32_t)((int32_t)(int16_t)vmx_h(a, 2*i) * (int16_t)vmx_h(b, 2*i))
        + (uint32_t)((int32_t)(int16_t)vmx_h(a, 2*i+1) * (int16_t)vmx_h(b, 2*i+1)));
    VMX_OUT;
#endif
}
#if VMX_USE_SSE2
VMX_INL void vmx_vmsumshs(VMX_D, VMX_A, VMX_B, VMX_C,uint32_t* vscr) {
    const __m128i a=vmx_x86_swap16(vmx_x86_load(a_));
    const __m128i b=vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i c=vmx_x86_swap32(vmx_x86_load(c_));
    const __m128i pair=_mm_madd_epi16(a,b);
    const __m128i total=_mm_add_epi32(pair,c);
    /* PMADDWD's sole overflow is +2^31 encoded as INT_MIN. No exact
     * signed halfword pair can sum to -2^31. For that special case a
     * negative addend produces an exact nonnegative result; otherwise
     * the exact sum exceeds INT_MAX. */
    const __m128i special=_mm_cmpeq_epi32(pair,_mm_set1_epi32(INT32_MIN));
    const __m128i cneg=_mm_srai_epi32(c,31);
    const __m128i special_sat=_mm_andnot_si128(cneg,special);
    const __m128i overflow=_mm_srai_epi32(_mm_and_si128(_mm_xor_si128(pair,total),
                                                       _mm_xor_si128(c,total)),31);
    const __m128i normal_sat=_mm_andnot_si128(special,overflow);
    const __m128i sat=_mm_or_si128(special_sat,normal_sat);
    const __m128i limit=_mm_xor_si128(_mm_set1_epi32(INT32_MAX),
                                     _mm_andnot_si128(special,_mm_srai_epi32(pair,31)));
    if(_mm_movemask_epi8(sat)) *vscr|=VMX_SAT;
    const __m128i r=_mm_or_si128(_mm_and_si128(sat,limit),_mm_andnot_si128(sat,total));
    vmx_x86_store(d_,vmx_x86_swap32(r));
}
#else
VMX_INL void vmx_vmsumshs(VMX_D, VMX_A, VMX_B, VMX_C, uint32_t* vscr) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 4; i++) {
        int64_t s = (int64_t)(int32_t)vmx_w(c, i) + (int64_t)(int16_t)vmx_h(a, 2 * i) * (int16_t)vmx_h(b, 2 * i)
                  + (int64_t)(int16_t)vmx_h(a, 2 * i + 1) * (int16_t)vmx_h(b, 2 * i + 1);
        vmx_sw(r, i, (uint32_t)vmx_sat_s(s, INT32_MIN, INT32_MAX, vscr)); } VMX_OUT; }

#endif

/* ---- sums across ---- */
VMX_INL void vmx_vsum4ubs(VMX_D, VMX_A, VMX_B, uint32_t* vscr) { VMX_ARGS_PREP;
    for (int i = 0; i < 4; i++) { int64_t s = vmx_w(b, i);
        for (int j = 0; j < 4; j++) s += a[4 * i + j];
        vmx_sw(r, i, vmx_sat_u(s, 0xFFFFFFFFll, vscr)); } VMX_OUT; }
VMX_INL void vmx_vsum4sbs(VMX_D, VMX_A, VMX_B, uint32_t* vscr) { VMX_ARGS_PREP;
    for (int i = 0; i < 4; i++) { int64_t s = (int32_t)vmx_w(b, i);
        for (int j = 0; j < 4; j++) s += (int8_t)a[4 * i + j];
        vmx_sw(r, i, (uint32_t)vmx_sat_s(s, INT32_MIN, INT32_MAX, vscr)); } VMX_OUT; }
VMX_INL void vmx_vsum4shs(VMX_D, VMX_A, VMX_B, uint32_t* vscr) { VMX_ARGS_PREP;
    for (int i = 0; i < 4; i++) {
        int64_t s = (int64_t)(int32_t)vmx_w(b, i) + (int16_t)vmx_h(a, 2 * i) + (int16_t)vmx_h(a, 2 * i + 1);
        vmx_sw(r, i, (uint32_t)vmx_sat_s(s, INT32_MIN, INT32_MAX, vscr)); } VMX_OUT; }
VMX_INL void vmx_vsum2sws(VMX_D, VMX_A, VMX_B, uint32_t* vscr) { VMX_ARGS_PREP;
    memset(r, 0, 16);
    for (int i = 0; i < 2; i++) {
        int64_t s = (int64_t)(int32_t)vmx_w(a, 2 * i) + (int32_t)vmx_w(a, 2 * i + 1) + (int32_t)vmx_w(b, 2 * i + 1);
        vmx_sw(r, 2 * i + 1, (uint32_t)vmx_sat_s(s, INT32_MIN, INT32_MAX, vscr)); } VMX_OUT; }
VMX_INL void vmx_vsumsws(VMX_D, VMX_A, VMX_B, uint32_t* vscr) { VMX_ARGS_PREP;
    memset(r, 0, 16);
    int64_t s = (int32_t)vmx_w(b, 3);
    for (int i = 0; i < 4; i++) s += (int32_t)vmx_w(a, i);
    vmx_sw(r, 3, (uint32_t)vmx_sat_s(s, INT32_MIN, INT32_MAX, vscr)); VMX_OUT; }

/* ---- packs: A's elements fill the high half, B's the low half ---- */
#define VMX_PACK(name, n, get, set, conv) \
VMX_INL void name(VMX_D, VMX_A, VMX_B, uint32_t* vscr) { VMX_ARGS_PREP; (void)vscr; \
    for (int i = 0; i < n; i++) { int64_t x = get(a, i); set(r, i, conv); } \
    for (int i = 0; i < n; i++) { int64_t x = get(b, i); set(r, n + i, conv); } VMX_OUT; }
#if VMX_USE_SSE2 && defined(PPU_VMX_WIDE_PACK) && PPU_VMX_WIDE_PACK
VMX_INL void vmx_vpkuhum(VMX_D,VMX_A,VMX_B,uint32_t* vscr) {
    (void)vscr;const __m128i m=_mm_set1_epi16(255);
    const __m128i x=_mm_and_si128(vmx_x86_swap16(vmx_x86_load(a_)),m);
    const __m128i y=_mm_and_si128(vmx_x86_swap16(vmx_x86_load(b_)),m);
    vmx_x86_store(d_,_mm_packus_epi16(x,y));
}
VMX_INL void vmx_vpkshus(VMX_D,VMX_A,VMX_B,uint32_t* vscr) {
    const __m128i x=vmx_x86_swap16(vmx_x86_load(a_)),y=vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i z=_mm_setzero_si128(),m=_mm_set1_epi16(255);
    const __m128i bad=_mm_or_si128(_mm_or_si128(_mm_cmpgt_epi16(z,x),_mm_cmpgt_epi16(x,m)),
                                  _mm_or_si128(_mm_cmpgt_epi16(z,y),_mm_cmpgt_epi16(y,m)));
    if(_mm_movemask_epi8(bad)) *vscr|=VMX_SAT;
    vmx_x86_store(d_,_mm_packus_epi16(x,y));
}
VMX_INL void vmx_vpkuhus(VMX_D,VMX_A,VMX_B,uint32_t* vscr) {
    const __m128i x=vmx_x86_swap16(vmx_x86_load(a_)),y=vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i m=_mm_set1_epi16(255),z=_mm_setzero_si128();
    const __m128i xx=_mm_cmpeq_epi16(_mm_andnot_si128(m,x),z);
    const __m128i yy=_mm_cmpeq_epi16(_mm_andnot_si128(m,y),z);
    if(_mm_movemask_epi8(_mm_and_si128(xx,yy))!=65535) *vscr|=VMX_SAT;
    vmx_x86_store(d_,_mm_packus_epi16(_mm_or_si128(_mm_and_si128(x,xx),_mm_andnot_si128(xx,m)),
                                      _mm_or_si128(_mm_and_si128(y,yy),_mm_andnot_si128(yy,m))));
}
VMX_INL void vmx_vpkshss(VMX_D,VMX_A,VMX_B,uint32_t* vscr) {
    const __m128i x=vmx_x86_swap16(vmx_x86_load(a_)),y=vmx_x86_swap16(vmx_x86_load(b_));
    const __m128i lo=_mm_set1_epi16(-128),hi=_mm_set1_epi16(127);
    const __m128i bad=_mm_or_si128(_mm_or_si128(_mm_cmpgt_epi16(lo,x),_mm_cmpgt_epi16(x,hi)),
                                  _mm_or_si128(_mm_cmpgt_epi16(lo,y),_mm_cmpgt_epi16(y,hi)));
    if(_mm_movemask_epi8(bad)) *vscr|=VMX_SAT;
    vmx_x86_store(d_,_mm_packs_epi16(x,y));
}
VMX_INL void vmx_vpkswss(VMX_D,VMX_A,VMX_B,uint32_t* vscr) {
    const __m128i x=vmx_x86_swap32(vmx_x86_load(a_)),y=vmx_x86_swap32(vmx_x86_load(b_));
    const __m128i lo=_mm_set1_epi32(-32768),hi=_mm_set1_epi32(32767);
    const __m128i bad=_mm_or_si128(_mm_or_si128(_mm_cmpgt_epi32(lo,x),_mm_cmpgt_epi32(x,hi)),
                                  _mm_or_si128(_mm_cmpgt_epi32(lo,y),_mm_cmpgt_epi32(y,hi)));
    if(_mm_movemask_epi8(bad)) *vscr|=VMX_SAT;
    vmx_x86_store(d_,vmx_x86_swap16(_mm_packs_epi32(x,y)));
}
#else
VMX_PACK(vmx_vpkuhum, 8, vmx_h, vmx_sb, (uint8_t)x)
VMX_PACK(vmx_vpkuhus, 8, vmx_h, vmx_sb, (uint8_t)vmx_sat_u(x, 0xFF, vscr))
VMX_PACK(vmx_vpkshus, 8, vmx_h, vmx_sb, (uint8_t)vmx_sat_u((int16_t)x, 0xFF, vscr))
VMX_PACK(vmx_vpkshss, 8, vmx_h, vmx_sb, (uint8_t)vmx_sat_s((int16_t)x, -128, 127, vscr))
VMX_PACK(vmx_vpkswss, 4, vmx_w, vmx_sh, (uint16_t)vmx_sat_s((int32_t)x, -32768, 32767, vscr))
#endif
VMX_PACK(vmx_vpkuwum, 4, vmx_w, vmx_sh, (uint16_t)x)

VMX_PACK(vmx_vpkuwus, 4, vmx_w, vmx_sh, (uint16_t)vmx_sat_u(x, 0xFFFF, vscr))

VMX_PACK(vmx_vpkswus, 4, vmx_w, vmx_sh, (uint16_t)vmx_sat_u((int32_t)x, 0xFFFF, vscr))


VMX_PACK(vmx_vpkpx, 4, vmx_w, vmx_sh, (uint16_t)(((x >> 24) & 1) << 15 | ((x >> 19) & 0x1F) << 10 |
                                                 ((x >> 11) & 0x1F) << 5 | ((x >> 3) & 0x1F)))

/* ---- unpacks (sign-extend; pixel 1:5:5:5 -> 8:8:8:8) ---- */
VMX_INL void vmx_vupkpx(VMX_D, VMX_B, int lo) { const uint8_t* b = (const uint8_t*)b_; uint8_t r[16];
    for (int i = 0; i < 4; i++) { uint16_t h = vmx_h(b, i + 4 * lo);
        r[4 * i] = (h & 0x8000) ? 0xFF : 0; r[4 * i + 1] = (h >> 10) & 0x1F;
        r[4 * i + 2] = (h >> 5) & 0x1F; r[4 * i + 3] = h & 0x1F; } VMX_OUT; }
#if VMX_USE_SSE2 && defined(PPU_VMX_WIDE_PACK) && PPU_VMX_WIDE_PACK
VMX_INL void vmx_vupksb(VMX_D,VMX_B,int lo) {
    const __m128i x=vmx_x86_load(b_),sign=_mm_cmpgt_epi8(_mm_setzero_si128(),x);
    vmx_x86_store(d_,vmx_x86_swap16(lo?_mm_unpackhi_epi8(x,sign):_mm_unpacklo_epi8(x,sign)));
}
VMX_INL void vmx_vupksh(VMX_D,VMX_B,int lo) {
    const __m128i x=vmx_x86_swap16(vmx_x86_load(b_)),sign=_mm_srai_epi16(x,15);
    vmx_x86_store(d_,vmx_x86_swap32(lo?_mm_unpackhi_epi16(x,sign):_mm_unpacklo_epi16(x,sign)));
}
#else
VMX_INL void vmx_vupksb(VMX_D, VMX_B, int lo) { const uint8_t* b = (const uint8_t*)b_; uint8_t r[16];
    for (int i = 0; i < 8; i++) vmx_sh(r, i, (uint16_t)(int16_t)(int8_t)b[i + 8 * lo]); VMX_OUT; }
VMX_INL void vmx_vupksh(VMX_D, VMX_B, int lo) { const uint8_t* b = (const uint8_t*)b_; uint8_t r[16];
    for (int i = 0; i < 4; i++) vmx_sw(r, i, (uint32_t)(int32_t)(int16_t)vmx_h(b, i + 4 * lo)); VMX_OUT; }
#endif

/* ---- whole-vector shifts ---- */
/* vsl / vsr: RPCS3 shifts each byte by that byte's own count (B byte & 7),
 * funnelling bits in from the neighbour; with all counts equal (the ISA's
 * defined case) this is the 128-bit shift. */
VMX_INL void vmx_vsl(VMX_D, VMX_A, VMX_B) { VMX_ARGS_PREP;
    for (int i = 0; i < 16; i++) { int s = b[i] & 7; uint8_t nx = i < 15 ? a[i + 1] : 0;
        r[i] = (uint8_t)((a[i] << s) | (s ? nx >> (8 - s) : 0)); } VMX_OUT; }
VMX_INL void vmx_vsr(VMX_D, VMX_A, VMX_B) { VMX_ARGS_PREP;
    for (int i = 0; i < 16; i++) { int s = b[i] & 7; uint8_t pv = i > 0 ? a[i - 1] : 0;
        r[i] = (uint8_t)((a[i] >> s) | (s ? pv << (8 - s) : 0)); } VMX_OUT; }
/* vslo / vsro: by octets, count from bits 1:4 of B's last byte */
VMX_INL void vmx_vslo(VMX_D, VMX_A, VMX_B) { VMX_ARGS_PREP; int n = (b[15] >> 3) & 15;
    for (int i = 0; i < 16; i++) r[i] = i + n < 16 ? a[i + n] : 0; VMX_OUT; }
VMX_INL void vmx_vsro(VMX_D, VMX_A, VMX_B) { VMX_ARGS_PREP; int n = (b[15] >> 3) & 15;
    for (int i = 0; i < 16; i++) r[i] = i - n >= 0 ? a[i - n] : 0; VMX_OUT; }

/* ======================================================================
 * floating point
 * ==================================================================== */

#define VMX_FBIN(name, op, flush_in) \
VMX_INL void name(VMX_D, VMX_A, VMX_B, uint32_t vscr) { VMX_ARGS_PREP; \
    for (int i = 0; i < 4; i++) { uint32_t x = vmx_w(a, i), y = vmx_w(b, i); \
        if (flush_in) { x = vmx_flush(x, vscr); y = vmx_flush(y, vscr); } \
        uint32_t z = vmx_u(op); vmx_sw(r, i, vmx_flush(vmx_vnan2(z, x, y), vscr)); } VMX_OUT; }

VMX_INL float vmx_maxf(float x, float y) {
    if (x != x || y != y) return x + y;
    if (x == 0 && y == 0) return signbit(x) ? y : x;      /* max(-0,+0) = +0 */
    return x > y ? x : y;
}
VMX_INL float vmx_minf(float x, float y) {
    if (x != x || y != y) return x + y;
    if (x == 0 && y == 0) return signbit(x) ? x : y;      /* min(-0,+0) = -0 */
    return x < y ? x : y;
}
VMX_FBIN(vmx_vaddfp, vmx_f(x) + vmx_f(y), 1)
VMX_FBIN(vmx_vsubfp, vmx_f(x) - vmx_f(y), 1)
VMX_FBIN(vmx_vmaxfp, vmx_maxf(vmx_f(x), vmx_f(y)), 0)
VMX_FBIN(vmx_vminfp, vmx_minf(vmx_f(x), vmx_f(y)), 0)

/* Fused multiply-add without a libm call per lane. Without -mfma, fmaf is a
 * software routine on MinGW, and vmaddfp/vnmsubfp called it once per lane. The
 * product of two floats is exact in double, so s = x*z + y has one double
 * rounding; rounding s to float then equals the correctly rounded fused result
 * unless s sits exactly on a float rounding midpoint (low 29 bits 0x10000000)
 * or outside the normal float range (zero, subnormal, overflow, inf, NaN).
 * Those rare cases still call fmaf, so every lane is bit-identical to fmaf.
 * ASSUMPTION: the host rounding mode is round-to-nearest (nothing in the
 * runtime changes MXCSR). */
VMX_INL float vmx_fmaf(float x, float z, float y) {
#if defined(__FMA__) || defined(__ARM_FEATURE_FMA)
    return fmaf(x, z, y);   /* one instruction with -mfma / arm64 fmadd */
#else
    const double s = (double)x * (double)z + (double)y;
    uint64_t u; memcpy(&u, &s, sizeof u);
    const uint32_t e = (uint32_t)(u >> 52) & 0x7FFu;
    if ((u & 0x1FFFFFFFull) != 0x10000000ull && e - (1023u - 126u) < 254u)
        return (float)s;
    return fmaf(x, z, y);
#endif
}
#if VMX_WIDE_FP
VMX_INL __m128i vmx_x86_flush(__m128i x,uint32_t vscr) {
    if (!(vscr&VMX_NJ)) return x;
    const __m128i exp=_mm_set1_epi32(0x7F800000),frac=_mm_set1_epi32(0x007FFFFF);
    const __m128i den=_mm_cmpeq_epi32(_mm_and_si128(x,exp),_mm_setzero_si128());
    return _mm_andnot_si128(_mm_and_si128(den,frac),x);
}
VMX_INL __m128 vmx_x86_float(const void* p,uint32_t vscr) {
    return _mm_castsi128_ps(vmx_x86_flush(vmx_x86_swap32(vmx_x86_load(p)),vscr));
}
VMX_INL void vmx_x86_fp_canonical(void* d,__m128 value,uint32_t vscr) {
    __m128i r=_mm_castps_si128(value);
    const __m128i abs=_mm_and_si128(r,_mm_set1_epi32(0x7FFFFFFF));
    const __m128i nan=_mm_cmpgt_epi32(abs,_mm_set1_epi32(0x7F800000));
    r=_mm_or_si128(_mm_andnot_si128(nan,r),_mm_and_si128(nan,_mm_set1_epi32(0x7FC00000)));
    vmx_x86_store(d,vmx_x86_swap32(vmx_x86_flush(r,vscr)));
}
#endif
#if VMX_WIDE_FP && defined(__FMA__)
VMX_INL void vmx_vmaddfp(VMX_D,VMX_A,VMX_B,VMX_C,uint32_t vscr) {
    const __m128 a=vmx_x86_float(a_,vscr),b=vmx_x86_float(b_,vscr),c=vmx_x86_float(c_,vscr);
    vmx_x86_fp_canonical(d_,_mm_fmadd_ps(a,c,b),vscr);
}
VMX_INL void vmx_vnmsubfp(VMX_D,VMX_A,VMX_B,VMX_C,uint32_t vscr) {
    const __m128 a=vmx_x86_float(a_,vscr),b=vmx_x86_float(b_,vscr),c=vmx_x86_float(c_,vscr);
    const __m128 r=_mm_fmadd_ps(a,c,_mm_xor_ps(b,_mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u))));
    vmx_x86_fp_canonical(d_,_mm_xor_ps(r,_mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u))),vscr);
}
#else
VMX_INL void vmx_vmaddfp(VMX_D, VMX_A, VMX_B, VMX_C, uint32_t vscr) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 4; i++) {
        float x = vmx_f(vmx_flush(vmx_w(a, i), vscr)), y = vmx_f(vmx_flush(vmx_w(b, i), vscr)),
              z = vmx_f(vmx_flush(vmx_w(c, i), vscr));
        vmx_sw(r, i, vmx_flush(vmx_fix(vmx_u(vmx_fmaf(x, z, y))), vscr)); } VMX_OUT; }
VMX_INL void vmx_vnmsubfp(VMX_D, VMX_A, VMX_B, VMX_C, uint32_t vscr) { VMX_ARGS_PREP; const uint8_t* c = (const uint8_t*)c_;
    for (int i = 0; i < 4; i++) {
        float x = vmx_f(vmx_flush(vmx_w(a, i), vscr)), y = vmx_f(vmx_flush(vmx_w(b, i), vscr)),
              z = vmx_f(vmx_flush(vmx_w(c, i), vscr));
        vmx_sw(r, i, vmx_flush(vmx_fix(vmx_u(-vmx_fmaf(x, z, -y))), vscr)); } VMX_OUT; }

#endif

#define VMX_FUN(name, expr, flush_in, nanmode) \
VMX_INL void name(VMX_D, VMX_B, uint32_t vscr) { const uint8_t* b = (const uint8_t*)b_; uint8_t r[16]; \
    for (int i = 0; i < 4; i++) { uint32_t y = vmx_w(b, i); if (flush_in) y = vmx_flush(y, vscr); \
        float f = vmx_f(y); uint32_t z = vmx_u(expr); \
        vmx_sw(r, i, nanmode == 2 ? vmx_flush(vmx_vnan1(z, y), vscr) : vmx_fix(z)); } VMX_OUT; }
#if VMX_WIDE_FP
/* Exact division/sqrt, not host reciprocal-estimate approximations.
 * Repair guest NaN payload precedence and signed flush semantics. */
VMX_INL void vmx_x86_recip(void* d,const void* b,uint32_t vscr,int root) {
    const __m128 x=vmx_x86_float(b,vscr);
    const __m128 r=_mm_div_ps(_mm_set1_ps(1.0f),root?_mm_sqrt_ps(x):x);
    uint32_t in[4],out[4];
    memcpy(in,&x,16);memcpy(out,&r,16);
    uint8_t bytes[16];
    for(int i=0;i<4;++i) vmx_sw(bytes,i,vmx_flush(vmx_vnan1(out[i],in[i]),vscr));
    memcpy(d,bytes,16);
}
VMX_INL void vmx_vrefp(VMX_D,VMX_B,uint32_t vscr) { vmx_x86_recip(d_,b_,vscr,0); }
VMX_INL void vmx_vrsqrtefp(VMX_D,VMX_B,uint32_t vscr) { vmx_x86_recip(d_,b_,vscr,1); }
#else
VMX_FUN(vmx_vrefp, 1.0f / f, 1, 2)
VMX_FUN(vmx_vrsqrtefp, 1.0f / sqrtf(f), 1, 2)
#endif
VMX_FUN(vmx_vexptefp, exp2f(f), 0, 1)
VMX_FUN(vmx_vlogefp, log2f(f), 0, 1)
VMX_FUN(vmx_vrfin, nearbyintf(f), 0, 2)      /* host default rounding: to nearest even */
VMX_FUN(vmx_vrfiz, truncf(f), 0, 2)
VMX_FUN(vmx_vrfip, ceilf(f), 1, 2)
VMX_FUN(vmx_vrfim, floorf(f), 1, 2)

/* int <-> float with a 2^uimm scale. uimm is 5 bits, so 2^-uimm and 2^uimm are
 * normal floats and the scaling is exact: the same results as ldexpf, without
 * a libm call per lane (which also kept these helpers out of line). */
VMX_INL float vmx_pow2(int e) { return vmx_f((uint32_t)(127 + e) << 23); }
VMX_INL void vmx_vcfux(VMX_D, VMX_B, unsigned uimm) { const uint8_t* b = (const uint8_t*)b_; uint8_t r[16];
    const float s = vmx_pow2(-(int)(uimm & 31u));
    for (int i = 0; i < 4; i++) vmx_sw(r, i, vmx_u((float)vmx_w(b, i) * s)); VMX_OUT; }
VMX_INL void vmx_vcfsx(VMX_D, VMX_B, unsigned uimm) { const uint8_t* b = (const uint8_t*)b_; uint8_t r[16];
    const float s = vmx_pow2(-(int)(uimm & 31u));
    for (int i = 0; i < 4; i++) vmx_sw(r, i, vmx_u((float)(int32_t)vmx_w(b, i) * s)); VMX_OUT; }
VMX_INL void vmx_vctsxs(VMX_D, VMX_B, unsigned uimm, uint32_t* vscr) { const uint8_t* b = (const uint8_t*)b_; uint8_t r[16];
    for (int i = 0; i < 4; i++) { float f = vmx_f(vmx_w(b, i)) * vmx_pow2((int)(uimm & 31u)); int32_t v;
        if (f != f) v = 0;
        else if (f < -2147483648.0f) { v = INT32_MIN; *vscr |= VMX_SAT; }
        else if (f >= 2147483648.0f) { v = INT32_MAX; *vscr |= VMX_SAT; }
        else v = (int32_t)f;
        vmx_sw(r, i, (uint32_t)v); } VMX_OUT; }
VMX_INL void vmx_vctuxs(VMX_D, VMX_B, unsigned uimm, uint32_t* vscr) { const uint8_t* b = (const uint8_t*)b_; uint8_t r[16];
    for (int i = 0; i < 4; i++) { float f = vmx_f(vmx_w(b, i)) * vmx_pow2((int)(uimm & 31u)); uint32_t v;
        if (f != f) v = 0;
        else if (f < 0.0f) { v = 0; *vscr |= VMX_SAT; }
        else if (f >= 4294967296.0f) { v = 0xFFFFFFFFu; *vscr |= VMX_SAT; }
        else v = (uint32_t)f;
        vmx_sw(r, i, v); } VMX_OUT; }

/* ---- compares; record forms return the CR6 nibble [all, 0, none, 0] ---- */
#define VMX_CMP(name, cnt, get, set, test) \
VMX_INL uint32_t name(VMX_D, VMX_A, VMX_B) { VMX_ARGS_PREP; int all = 1, none = 1; \
    for (int i = 0; i < cnt; i++) { uint64_t x = get(a, i), y = get(b, i); (void)x; (void)y; int t = (test); \
        all &= t; none &= !t; set(r, i, t ? ~0ull : 0); } VMX_OUT; return (uint32_t)(all << 3 | none << 1); }
VMX_INL void vmx_sb64(uint8_t* v, int i, uint64_t x) { v[i] = (uint8_t)x; }
VMX_INL void vmx_sh64(uint8_t* v, int i, uint64_t x) { vmx_sh(v, i, (uint16_t)x); }
VMX_INL void vmx_sw64(uint8_t* v, int i, uint64_t x) { vmx_sw(v, i, (uint32_t)x); }
#if VMX_USE_SSE2
/* Equality is endian-independent; greater-than first converts the guest
 * lanes to native byte order. Unsigned comparison biases the sign bit.
 * A true lane has every byte set, so mask results already have guest
 * byte order. CR6[LT/EQ] records all/none, as in the scalar helpers. */
#define VMX_X86_CMP(name, convert, op, bias) \
VMX_INL uint32_t name(VMX_D, VMX_A, VMX_B) { \
    const __m128i x = _mm_xor_si128(convert(vmx_x86_load(a_)), bias); \
    const __m128i y = _mm_xor_si128(convert(vmx_x86_load(b_)), bias); \
    const __m128i r = op(x, y); \
    const int mask = _mm_movemask_epi8(r); \
    vmx_x86_store(d_, r); \
    return (uint32_t)((mask == 0xffff ? 8 : 0) | (mask == 0 ? 2 : 0)); \
}
VMX_X86_CMP(vmx_vcmpequb, vmx_x86_bytes, _mm_cmpeq_epi8, _mm_setzero_si128())
VMX_X86_CMP(vmx_vcmpequh, vmx_x86_bytes, _mm_cmpeq_epi16, _mm_setzero_si128())
VMX_X86_CMP(vmx_vcmpequw, vmx_x86_bytes, _mm_cmpeq_epi32, _mm_setzero_si128())
VMX_X86_CMP(vmx_vcmpgtub, vmx_x86_bytes, _mm_cmpgt_epi8, _mm_set1_epi8(-128))
VMX_X86_CMP(vmx_vcmpgtuh, vmx_x86_swap16, _mm_cmpgt_epi16, _mm_set1_epi16(-32768))
VMX_X86_CMP(vmx_vcmpgtuw, vmx_x86_swap32, _mm_cmpgt_epi32, _mm_set1_epi32(INT32_MIN))
VMX_X86_CMP(vmx_vcmpgtsb, vmx_x86_bytes, _mm_cmpgt_epi8, _mm_setzero_si128())
VMX_X86_CMP(vmx_vcmpgtsh, vmx_x86_swap16, _mm_cmpgt_epi16, _mm_setzero_si128())
VMX_X86_CMP(vmx_vcmpgtsw, vmx_x86_swap32, _mm_cmpgt_epi32, _mm_setzero_si128())
#undef VMX_X86_CMP
#undef VMX_X86_SAT
#else
VMX_CMP(vmx_vcmpequb, 16, vmx_b, vmx_sb64, x == y)
VMX_CMP(vmx_vcmpequh, 8, vmx_h, vmx_sh64, x == y)
VMX_CMP(vmx_vcmpequw, 4, vmx_w, vmx_sw64, x == y)
VMX_CMP(vmx_vcmpgtub, 16, vmx_b, vmx_sb64, x > y)
VMX_CMP(vmx_vcmpgtuh, 8, vmx_h, vmx_sh64, x > y)
VMX_CMP(vmx_vcmpgtuw, 4, vmx_w, vmx_sw64, x > y)
VMX_CMP(vmx_vcmpgtsb, 16, vmx_b, vmx_sb64, (int8_t)x > (int8_t)y)
VMX_CMP(vmx_vcmpgtsh, 8, vmx_h, vmx_sh64, (int16_t)x > (int16_t)y)
VMX_CMP(vmx_vcmpgtsw, 4, vmx_w, vmx_sw64, (int32_t)x > (int32_t)y)
#endif
VMX_CMP(vmx_vcmpeqfp, 4, vmx_w, vmx_sw64, vmx_f((uint32_t)x) == vmx_f((uint32_t)y))
VMX_CMP(vmx_vcmpgefp, 4, vmx_w, vmx_sw64, vmx_f((uint32_t)x) >= vmx_f((uint32_t)y))
VMX_CMP(vmx_vcmpgtfp, 4, vmx_w, vmx_sw64, vmx_f((uint32_t)x) > vmx_f((uint32_t)y))
/* vcmpbfp: bit 31 = !(a <= b), bit 30 = !(a >= -b); CR6 EQ = every lane in bounds */
VMX_INL uint32_t vmx_vcmpbfp(VMX_D, VMX_A, VMX_B) { VMX_ARGS_PREP; int inb = 1;
    for (int i = 0; i < 4; i++) { float x = vmx_f(vmx_w(a, i)), y = vmx_f(vmx_w(b, i));
        uint32_t v = (!(x <= y) ? 0x80000000u : 0) | (!(x >= -y) ? 0x40000000u : 0);
        inb &= v == 0; vmx_sw(r, i, v); } VMX_OUT; return (uint32_t)(inb << 1); }

#ifdef __cplusplus
}
#endif
#endif /* PPU_VMX_H */
