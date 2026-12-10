#define _POSIX_C_SOURCE 200809L
#define main test_main
#include "test_spu_avx2_int_to_float.c"
#undef main
#include <time.h>
#define COUNT 1024
#define ROUNDS 18000
static __m128i input[COUNT];
static volatile uint32_t sink;
#define MAKE(NAME, EXPR) \
__attribute__((noinline)) static uint32_t NAME(void) { \
 __m128i sum=_mm_setzero_si128(); \
 for(unsigned j=0;j<ROUNDS;j++) { \
   /* Keep input reloads between rounds, do not constant-fold across them. */ \
   __asm__ volatile("" ::: "memory"); \
   for(unsigned i=0;i<COUNT;i++){ __m128i v=input[i]; sum=_mm_add_epi32(sum,(EXPR)); } \
 } return (uint32_t)_mm_cvtsi128_si32(sum); }
MAKE(old_s,previous(v,155,1))
MAKE(new_s,spu_avx2_csflt(v,155))
MAKE(old_u,previous(v,155,0))
MAKE(new_u,spu_avx2_cuflt(v,155))
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint32_t(*fn)(void),uint32_t expected){double t=now();uint32_t r=fn();double elapsed=now()-t;assert(r==expected);sink=r;return elapsed*1e9/(COUNT*(double)ROUNDS);}
int main(void){for(unsigned i=0;i<COUNT;i++){uint32_t a[4];for(unsigned j=0;j<4;j++)a[j]=next();input[i]=_mm_loadu_si128((const __m128i*)a);}uint32_t s=old_s(),u=old_u();assert(new_s()==s&&new_u()==u);for(unsigned r=0;r<7;r++){double a,b,c,d;if(r&1){b=bench(new_s,s);a=bench(old_s,s);d=bench(new_u,u);c=bench(old_u,u);}else{a=bench(old_s,s);b=bench(new_s,s);c=bench(old_u,u);d=bench(new_u,u);}printf("%u signed %.3f %.3f unsigned %.3f %.3f ns/vector\n",r,a,b,c,d);}return 0;}
