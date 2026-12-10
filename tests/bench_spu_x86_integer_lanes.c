#define _POSIX_C_SOURCE 200809L
#define main test_main
#include "test_spu_x86_integer_lanes.c"
#undef main
#include <time.h>
#define COUNT 1024u
#define ROUNDS 18000u
static __m128i input[COUNT];static uint32_t shifts[COUNT];static volatile uint32_t sink;
#define MAKE(NAME,EXPR) __attribute__((noinline)) static uint32_t NAME(void){ \
    __m128i sum=_mm_setzero_si128(); \
    for(unsigned j=0;j<ROUNDS;j++){__asm__ volatile("":::"memory"); \
        for(unsigned i=0;i<COUNT;i++){__m128i a=input[i];sum=_mm_add_epi32(sum,(EXPR));}} \
    return (uint32_t)_mm_cvtsi128_si32(sum);}
MAKE(old_l,old_quad(a,shifts[i],0))
MAKE(new_l,new_quad(a,shifts[i],0))
MAKE(old_r,old_quad(a,shifts[i],2))
MAKE(new_r,new_quad(a,shifts[i],2))
MAKE(old_o,old_quad(a,shifts[i],1))
MAKE(new_o,new_quad(a,shifts[i],1))
MAKE(old_i,old_quad(a,3,2))
MAKE(new_i,new_quad(a,3,2))
MAKE(old_c,old_clz(a))
MAKE(new_c,spu_x86_clz(a))
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(void),uint32_t expect){double t=now();uint32_t v=fn();double dt=now()-t;assert(v==expect);sink=v;return dt*1e9/(COUNT*(double)ROUNDS);}
int main(void){
    for(unsigned i=0;i<COUNT;i++){uint32_t a[4];for(unsigned j=0;j<4;j++)a[j]=next()>>(next()&31u);memcpy(&input[i],a,16);shifts[i]=next();}
    uint32_t(*old[])(void)={old_l,old_r,old_o,old_i,old_c},(*new[])(void)={new_l,new_r,new_o,new_i,new_c};
    const char* name[]={"left_variable","right_variable","rotate_variable","right_immediate3","clz"};
    for(unsigned k=0;k<5;k++){
        uint32_t expect=old[k]();assert(new[k]()==expect);
        for(unsigned r=0;r<7;r++){
            double a,b;if(r&1){b=bench(new[k],expect);a=bench(old[k],expect);}else{a=bench(old[k],expect);b=bench(new[k],expect);}
            printf("%s %u %.3f %.3f ns/vector\n",name[k],r,a,b);
        }
    }return 0;
}
