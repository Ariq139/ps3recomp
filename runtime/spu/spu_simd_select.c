#include "spu_simd_select.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdatomic.h>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
#include <cpuid.h>
int ps3_spu_has_avx2(void)
{
    unsigned a,b,c,d;
    if (__get_cpuid_max(0,NULL)<7) return 0;
    __cpuid_count(1,0,a,b,c,d);
    if ((c & ((1u<<27)|(1u<<28)))!=((1u<<27)|(1u<<28))) return 0;
    /* xgetbv is legal only after OSXSAVE has been established. */
    __asm__ volatile("xgetbv":"=a"(a),"=d"(d):"c"(0));
    if ((a&6u)!=6u) return 0;
    __cpuid_count(7,0,a,b,c,d);
    return (b&(1u<<5))!=0;
}
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
int ps3_spu_has_avx2(void)
{
    int r[4];
    __cpuid(r,0);
    if (r[0]<7) return 0;
    __cpuidex(r,1,0);
    if (((unsigned)r[2]&((1u<<27)|(1u<<28)))!=((1u<<27)|(1u<<28))) return 0;
    if ((_xgetbv(0)&6u)!=6u) return 0;
    __cpuidex(r,7,0);
    return ((unsigned)r[1]&(1u<<5))!=0;
}
#else
int ps3_spu_has_avx2(void) { return 0; }
#endif

int ps3_spu_use_avx2(void)
{
    static atomic_int selected;
    int mode=atomic_load_explicit(&selected,memory_order_acquire);
    if (!mode) {
        const char* env=getenv("P5_SPU_SIMD");
        const int request=!env || !strcmp(env,"AUTO") || !strcmp(env,"AVX2");
        const int wanted=request && ps3_spu_has_avx2()?2:1;
        int expected=0;
        if (atomic_compare_exchange_strong_explicit(&selected,&expected,wanted,
                memory_order_acq_rel,memory_order_acquire)) {
            mode=wanted;
            fprintf(stderr,"[spu-simd] selected %s (requested %s)\n",
                    mode==2?"AVX2":"SSE",env?env:"AUTO");
        } else mode=expected;
    }
    return mode==2;
}
