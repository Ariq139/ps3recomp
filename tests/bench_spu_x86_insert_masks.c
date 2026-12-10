#define _POSIX_C_SOURCE 200809L
#define main test_main
#include "test_spu_x86_insert_masks.c"
#undef main
#include <time.h>
#define COUNT 1024u
#define ROUNDS 18000u
static uint32_t addresses[COUNT];
static volatile uint32_t sink;
#define MAKE(NAME,EXPR) __attribute__((noinline)) static uint32_t NAME(void){ \
    __m128i sum=_mm_setzero_si128(); \
    for(unsigned j=0;j<ROUNDS;j++){__asm__ volatile("":::"memory"); \
        for(unsigned i=0;i<COUNT;i++){uint32_t p=addresses[i];sum=_mm_add_epi32(sum,(EXPR));}} \
    return (uint32_t)_mm_cvtsi128_si32(sum);}
MAKE(old_b,previous(p,1,1))
MAKE(new_b,spu_insert_mask(p,1))
MAKE(old_h,previous(p,2,1))
MAKE(new_h,spu_insert_mask(p,2))
MAKE(old_w,previous(p,4,1))
MAKE(new_w,spu_insert_mask(p,4))
MAKE(old_d,previous(p,8,1))
MAKE(new_d,spu_insert_mask(p,8))
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(void),uint32_t expected){double t=now();uint32_t r=fn();double dt=now()-t;assert(r==expected);sink=r;return dt*1e9/(COUNT*(double)ROUNDS);}
int main(void){
    for(unsigned i=0;i<COUNT;i++)addresses[i]=next();
    uint32_t(*old[])(void)={old_b,old_h,old_w,old_d},(*new[])(void)={new_b,new_h,new_w,new_d};
    const char* names[]={"byte","half","word","dword"};
    for(unsigned k=0;k<4;k++){
        uint32_t expected=old[k]();assert(new[k]()==expected);
        for(unsigned r=0;r<7;r++){
            double a,b;if(r&1){b=bench(new[k],expected);a=bench(old[k],expected);}else{a=bench(old[k],expected);b=bench(new[k],expected);}
            printf("%s %u %.3f %.3f ns/vector\n",names[k],r,a,b);
        }
    }
    return 0;
}
