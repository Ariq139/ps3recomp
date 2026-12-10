/* Synthetic normal-range and zero-containing workloads; no slow-lane
 * reference costs are included in the timed previous path. */
#define _POSIX_C_SOURCE 200809L
#define main test_main
#include "test_spu_avx2_float_mul.c"
#undef main
#include <time.h>
#define COUNT 1024u
#define ROUNDS 12000u
static __m128i input_a[COUNT],input_b[COUNT];
static volatile uint32_t sink;
#define MAKE(NAME,EXPR) __attribute__((noinline)) static uint32_t NAME(void){ \
    __m128i sum=_mm_setzero_si128(); \
    for(unsigned j=0;j<ROUNDS;j++){__asm__ volatile("":::"memory"); \
        for(unsigned i=0;i<COUNT;i++){__m128i a=input_a[i],b=input_b[i];sum=_mm_add_epi32(sum,(EXPR));}} \
    return (uint32_t)_mm_cvtsi128_si32(sum);}
MAKE(old_mul,previous(a,b))
MAKE(new_mul,spu_avx2_fm_exact(a,b))
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(void),uint32_t expect){double t=now();uint32_t r=fn();double dt=now()-t;assert(r==expect);sink=r;return dt*1e9/(COUNT*(double)ROUNDS);}
int main(void)
{
    for(unsigned mode=0;mode<2;mode++){
        for(unsigned i=0;i<COUNT;i++){
            uint32_t a[4],b[4];
            for(unsigned j=0;j<4;j++){
                /* Products of these operands always fit the ordinary normal
                 * range (or exact zero); no invalid previous fast lanes. */
                a[j]=(next()&0x807fffffu)|((112+next()%32u)<<23);
                b[j]=(next()&0x807fffffu)|((112+next()%32u)<<23);
                if(mode&&!(next()%8u))a[j]&=0x80000000u;
                if(mode&&!(next()%8u))b[j]&=0x80000000u;
            }
            input_a[i]=_mm_loadu_si128((const __m128i*)a);input_b[i]=_mm_loadu_si128((const __m128i*)b);
        }
        uint32_t expect=old_mul();assert(new_mul()==expect);
        for(unsigned r=0;r<7;r++){
            double a,b;if(r&1){b=bench(new_mul,expect);a=bench(old_mul,expect);}else{a=bench(old_mul,expect);b=bench(new_mul,expect);}
            printf("%s %u %.3f %.3f ns/vector\n",mode?"zeros":"normal",r,a,b);
        }
    }
    return 0;
}
