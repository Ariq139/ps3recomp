#define _POSIX_C_SOURCE 200809L
#define main test_main
#include "test_spu_x86_byte_masks.c"
#undef main
#include <time.h>
#define COUNT 1024u
#define ROUNDS 15000u
static __m128i input[COUNT];
static uint32_t counts[COUNT];
static volatile uint32_t sink;
#define MAKE(NAME,EXPR) __attribute__((noinline)) static uint32_t NAME(void){ \
    __m128i sum=_mm_setzero_si128(); \
    for(unsigned j=0;j<ROUNDS;j++){__asm__ volatile("":::"memory"); \
        for(unsigned i=0;i<COUNT;i++){__m128i v=input[i];uint32_t c=counts[i];sum=_mm_add_epi32(sum,(EXPR));}} \
    return (uint32_t)_mm_cvtsi128_si32(sum);}
MAKE(old_r,old_apply(v,c,0))
MAKE(new_r,new_apply(v,c,0))
MAKE(old_l,old_apply(v,c,1))
MAKE(new_l,new_apply(v,c,1))
MAKE(old_m,old_apply(v,0u-c,2))
MAKE(new_m,new_apply(v,0u-c,2))
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(void),uint32_t expect){double t=now();uint32_t r=fn();double dt=now()-t;assert(r==expect);sink=r;return dt*1e9/(COUNT*(double)ROUNDS);}
int main(void){
    for(unsigned i=0;i<COUNT;i++){uint32_t a[4];for(unsigned j=0;j<4;j++)a[j]=next();input[i]=_mm_loadu_si128((const __m128i*)a);counts[i]=next();}
    uint32_t(*old[])(void)={old_r,old_l,old_m};uint32_t(*new[])(void)={new_r,new_l,new_m};const char* name[]={"rotate","left","right"};
    for(unsigned k=0;k<3;k++){uint32_t expect=old[k]();assert(new[k]()==expect);for(unsigned r=0;r<7;r++){double a,b;if(r&1){b=bench(new[k],expect);a=bench(old[k],expect);}else{a=bench(old[k],expect);b=bench(new[k],expect);}printf("%s %u %.3f %.3f ns/vector\n",name[k],r,a,b);}}
    return 0;
}
