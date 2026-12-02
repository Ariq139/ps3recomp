#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <fenv.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(__SSE4_1__) || defined(__AVX2__)
#define RSX_HAVE_SSE41 1
#elif defined(__aarch64__) && defined(__ARM_NEON)
#define RSX_HAVE_NEON 1
#else
#error This regression requires the actual SSE4.1 or AArch64 NEON path
#endif
#include "../libs/video/rsx_vertex_normalize.h"

/* Volatile operands force the scalar division at the current rounding mode. */
static float scalar(float x, float d)
{
    volatile float a = x, b = d;
    return a / b;
}

static void check_range(int first, int end, int unorm)
{
    for (int i = first; i < end; i += 4) {
        float in[4], got[4], expected[4];
        for (int j = 0; j < 4; ++j) {
            in[j] = (float)(i+j);
            expected[j] = scalar(in[j], unorm ? 255.0f : 32767.0f);
        }
#if defined(RSX_HAVE_SSE41)
        __m128 x = _mm_loadu_ps(in);
        _mm_storeu_ps(got, unorm ? rsx_div255(x) : rsx_div32767(x));
#else
        float32x4_t x = vld1q_f32(in);
        vst1q_f32(got, unorm ? rsx_div255_neon(x) : rsx_div32767_neon(x));
#endif
        assert(!memcmp(got, expected, sizeof got));
    }
}

int main(void)
{
    const int saved = fegetround();
    const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    assert(saved != -1);
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; ++i) {
        assert(fesetround(modes[i]) == 0);
        check_range(0, 256, 1);
        check_range(-32768, 32768, 0);
    }
    assert(fesetround(saved) == 0);
    puts("RSX vector normalization: 263168 bit-exact values across four rounding modes PASS");
    return 0;
}
