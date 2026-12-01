/* Exact differential regression for the conditional SSE boundary check and
 * optional bitwise truncation. Compile without fast-math/FP contraction. */
#include "spu_helpers.h"
#include "../../../tests/spu_ls_watch_fixture.h"
#include <fenv.h>
#include <stdio.h>
static uint32_t rng=0x74d159b1u;
static uint32_t next_word(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
static int same(u128 a,u128 b) { return !memcmp(&a,&b,sizeof(a)); }
int main(void)
{
    const int modes[]={FE_TONEAREST,FE_DOWNWARD,FE_UPWARD,FE_TOWARDZERO};
    for (unsigned m=0;m<4;++m) {
        if (fesetround(modes[m])) return 1;
        for (unsigned i=0;i<200000;++i) {
            u128 a,b,c;
            for (unsigned j=0;j<4;++j) {
                a._u32[j]=next_word(); b._u32[j]=next_word(); c._u32[j]=next_word();
                if (i%4==0) { a._u32[j]=0x3f800000u|(next_word()&0x7fffffu);
                    b._u32[j]=0x3f800000u; c._u32[j]=(next_word()&0x80000000u)|0x00800000u; }
                if (i%4==1) { a._u32[j]=0x3f800000u; c._u32[j]=b._u32[j]^0x80000000u; }
                if (i%4==2) { a._u32[j]=next_word()&0x807fffffu; }
            }
#define CHECK_OP(op,...) do { if(!same(spu_##op(__VA_ARGS__),spu_##op##_ref(__VA_ARGS__))) { \
    fprintf(stderr,"mode=%u iteration=%u op=" #op "\n",m,i); return 1; } } while(0)
            CHECK_OP(fa,a,b); CHECK_OP(fs,a,b); CHECK_OP(fm,a,b);
            CHECK_OP(fma,a,b,c); CHECK_OP(fms,a,b,c); CHECK_OP(fnms,a,b,c);
#undef CHECK_OP
        }
    }
    fesetround(FE_TONEAREST);
    puts("all four host rounding modes: exact SPU results");
    return 0;
}
