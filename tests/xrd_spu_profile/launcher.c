/* This translation unit must never require more than baseline x86-64. */
#include <stdio.h>
#if !defined(__SSE2__) || defined(__AVX__) || defined(__SSE4_1__)
#error "XRD SPU launcher must be compiled for baseline x86-64"
#endif
#if !defined(XRD_TEST_ISA) || XRD_TEST_ISA < 0 || XRD_TEST_ISA > 3
#error "missing ISA selection"
#endif
extern int xrd_spu_test_main(void);
int main(void)
{
#if XRD_TEST_ISA == 2
    if (!__builtin_cpu_supports("sse4.1")) {
        puts("SKIP: SSE4.1 unavailable");
        return 77;
    }
#elif XRD_TEST_ISA == 3
    if (!__builtin_cpu_supports("avx2")) {
        puts("SKIP: AVX2 unavailable");
        return 77;
    }
#endif
    return xrd_spu_test_main();
}
