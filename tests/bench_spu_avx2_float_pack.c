/* Synthetic microbenchmark, not a game trace. Compile without fast math. */
#define _POSIX_C_SOURCE 200809L
#define main differential_main
#include "test_spu_avx2_float_pack.c"
#undef main
#include <time.h>
#define COUNT 1024u
#define ROUNDS 8000u
static __m128i in_a[COUNT],in_b[COUNT],in_c[COUNT];
static volatile uint32_t sink;
#define MAKE(NAME,OP,FAST) __attribute__((noinline)) static uint32_t NAME(void){ \
    __m128i acc=_mm_setzero_si128(); \
    for(unsigned j=0;j<ROUNDS;j++){__asm__ volatile("":::"memory"); \
        for(unsigned i=0;i<COUNT;i++)acc=_mm_add_epi32(acc,apply(in_a[i],in_b[i],in_c[i],OP,FAST));} \
    return (uint32_t)_mm_cvtsi128_si32(acc);}
MAKE(old_fma,2,0)
MAKE(new_fma,2,1)
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(void),uint32_t expect){double t=now();uint32_t r=fn();double dt=now()-t;assert(r==expect);sink=r;return dt*1e9/(COUNT*(double)ROUNDS);}
int main(void){
    uint32_t(*old)(void)=old_fma;uint32_t(*new)(void)=new_fma;
    for(unsigned mode=0;mode<2;mode++){
        for(unsigned i=0;i<COUNT;i++){
            uint32_t a[4],b[4],c[4];
            for(unsigned j=0;j<4;j++){
                a[j]=(next()&0x807fffffu)|((120u+next()%16u)<<23);
                b[j]=(next()&0x807fffffu)|((120u+next()%16u)<<23);
                c[j]=(next()&0x807fffffu)|((120u+next()%16u)<<23);
                if(mode && next()%8u==0)a[j]=(a[j]&0x807fffffu)|(254u<<23);
                if(mode && next()%8u==0)b[j]=(b[j]&0x807fffffu)|(1u<<23);
            }
            in_a[i]=_mm_loadu_si128((const __m128i*)a);in_b[i]=_mm_loadu_si128((const __m128i*)b);in_c[i]=_mm_loadu_si128((const __m128i*)c);
        }
        uint32_t expect=old();assert(new()==expect);
        for(unsigned r=0;r<7;r++){
            double a,b;if(r&1){b=bench(new,expect);a=bench(old,expect);}else{a=bench(old,expect);b=bench(new,expect);}
            printf("%s %u %.3f %.3f ns/vector\n",mode?"mixed":"normal",r,a,b);
        }
    }
    return 0;
}
