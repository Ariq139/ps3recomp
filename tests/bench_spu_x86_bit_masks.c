#define _POSIX_C_SOURCE 200809L
#define main test_main
#include "test_spu_x86_bit_masks.c"
#undef main
#include <time.h>
#define COUNT 1024u
#define ROUNDS 18000u
static __m128i input[COUNT];static volatile uint32_t sink;
#define MAKE(NAME,EXPR) __attribute__((noinline)) static uint32_t NAME(void){ \
    __m128i sum=_mm_setzero_si128(); \
    for(unsigned j=0;j<ROUNDS;j++){__asm__ volatile("":::"memory"); \
        for(unsigned i=0;i<COUNT;i++){__m128i a=input[i];sum=_mm_add_epi32(sum,(EXPR));}} \
    return (uint32_t)_mm_cvtsi128_si32(sum);}
MAKE(old_f,old_fsm(a))
MAKE(new_f,spu_x86_fsm(a))
MAKE(old_h,old_fsmh(a))
MAKE(new_h,spu_x86_fsmh(a))
MAKE(old_b,old_fsmb(a))
MAKE(new_b,spu_x86_fsmb(a))
MAKE(old_g,old_gb(a))
MAKE(new_g,spu_x86_gb(a))
MAKE(old_gh,old_gbh(a))
MAKE(new_gh,spu_x86_gbh(a))
MAKE(old_gb_,old_gbb(a))
MAKE(new_gb_,spu_x86_gbb(a))
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(void),uint32_t expect){double t=now();uint32_t v=fn();double dt=now()-t;assert(v==expect);sink=v;return dt*1e9/(COUNT*(double)ROUNDS);}
int main(void){
    for(unsigned i=0;i<COUNT;i++){vec a;for(unsigned j=0;j<4;j++)a.w[j]=next();input[i]=a.v;}
    uint32_t(*old[])(void)={old_f,old_h,old_b,old_g,old_gh,old_gb_},(*new[])(void)={new_f,new_h,new_b,new_g,new_gh,new_gb_};
    const char* names[]={"fsm","fsmh","fsmb","gb","gbh","gbb"};
    for(unsigned k=0;k<6;k++){
        uint32_t expect=old[k]();assert(new[k]()==expect);
        for(unsigned r=0;r<7;r++){
            double a,b;if(r&1){b=bench(new[k],expect);a=bench(old[k],expect);}else{a=bench(old[k],expect);b=bench(new[k],expect);}
            printf("%s %u %.3f %.3f ns/vector\n",names[k],r,a,b);
        }
    }return 0;
}
