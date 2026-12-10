/* POSIX x86 microbenchmark; build at -O3 -mavx2 or -msse2 -mno-avx. */
#define _POSIX_C_SOURCE 200809L
#define main differential_main
#include "test_spu_sse_float_compare.c"
#undef main
#include <time.h>
#define COUNT 1024u
#define ROUNDS 12000u
static __m128i input_a[COUNT],input_b[COUNT];
static volatile uint32_t sink;
#define MAKE(NAME, EXPR) \
__attribute__((noinline)) static uint32_t NAME(void) { \
    __m128i sum=_mm_setzero_si128(); \
    for(unsigned j=0;j<ROUNDS;j++){ \
        __asm__ volatile("" ::: "memory"); \
        for(unsigned i=0;i<COUNT;i++){ \
            __m128i a=input_a[i],b=input_b[i]; \
            sum=_mm_add_epi32(sum,(EXPR)); \
        } \
    } return (uint32_t)_mm_cvtsi128_si32(sum); \
}
MAKE(old_eq,OLD_FCEQ(a,b))
MAKE(new_eq,spu_sse_fceq(a,b))
MAKE(old_gt,OLD_FCGT(a,b))
MAKE(new_gt,spu_sse_fcgt(a,b))
MAKE(old_meq,OLD_FCMEQ(a,b))
MAKE(new_meq,spu_sse_fcmeq(a,b))
MAKE(old_mgt,OLD_FCMGT(a,b))
MAKE(new_mgt,spu_sse_fcmgt(a,b))
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(void),uint32_t expect){double t=now();uint32_t r=fn();double elapsed=now()-t;assert(r==expect);sink=r;return elapsed*1e9/(COUNT*(double)ROUNDS);}
int main(void)
{
    uint32_t(*old[])(void)={old_eq,old_gt,old_meq,old_mgt};
    uint32_t(*new[])(void)={new_eq,new_gt,new_meq,new_mgt};
    const char* names[]={"fceq","fcgt","fcmeq","fcmgt"};
    for(unsigned i=0;i<COUNT;i++){
        uint32_t a[4],b[4];
        for(unsigned j=0;j<4;j++){a[j]=next();b[j]=j==0?a[j]:j==1?a[j]^0x80000000u:next();}
        input_a[i]=_mm_loadu_si128((const __m128i*)a);input_b[i]=_mm_loadu_si128((const __m128i*)b);
    }
    for(unsigned k=0;k<4;k++){
        uint32_t expect=old[k]();assert(new[k]()==expect);
        for(unsigned r=0;r<7;r++){
            double a,b;if(r&1){b=bench(new[k],expect);a=bench(old[k],expect);}else{a=bench(old[k],expect);b=bench(new[k],expect);}
            printf("%s %u %.3f %.3f ns/vector\n",names[k],r,a,b);
        }
    }
    return 0;
}
