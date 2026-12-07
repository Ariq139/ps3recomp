#define PS3RECOMP_OPTIMIZE 1
#include "../runtime/spu/spu_helpers.h"
#include <assert.h>
#include <stdio.h>
static uint32_t state=0x8371bc17;
static unsigned rnd(void) { state^=state<<13; state^=state>>17; state^=state<<5; return state; }
int main(void) {
    for(unsigned trial=0;trial<50000;trial++) {
        u128 a,b,c,ma,mb,fill;
        for(unsigned i=0;i<16;i++) {
            a._u8[i]=(uint8_t)rnd(); b._u8[i]=(uint8_t)rnd();
            unsigned s=trial<256?trial:rnd()&255;
            c._u8[i]=(uint8_t)s; ma._u8[i]=mb._u8[i]=128; fill._u8[i]=0;
            if(s<128) (s&16?mb._u8:ma._u8)[i]=(uint8_t)((s&15)^3);
            else fill._u8[i]=s>=224?128:s>=192?255:0;
        }
        u128 got=SPU_SHUFB_CONST(a,b,c,ma,mb,fill), want=spu_shufb_ref(a,b,c);
        assert(!memcmp(&got,&want,16));
        c=spu_shufb_mask_words(0x0c0d0e0fu,0x0c0d0e0fu,0x0c0d0e0fu,0x0c0d0e0fu);
        ma=spu_shufb_mask_words(0x0f0e0d0cu,0x0f0e0d0cu,0x0f0e0d0cu,0x0f0e0d0cu);
        mb=spu_shufb_mask_words(0x80808080u,0x80808080u,0x80808080u,0x80808080u);
        fill=spu_shufb_mask_words(0,0,0,0);
        got=SPU_SHUFB_WORD(a,b,c,a,255,ma,mb,fill); want=spu_shufb_ref(a,b,c);
        assert(!memcmp(&got,&want,16));
        u128 expected=c;
        got=SPU_SHUFB_GUARDED_WORD(a,b,c,a,255,expected,ma,mb,fill);
        assert(!memcmp(&got,&want,16));
        c._u8[trial&15]^=0x10; /* simulated overwritten LS mask */
        want=spu_shufb_ref(a,b,c);
        got=SPU_SHUFB_GUARDED_WORD(a,b,c,a,255,expected,ma,mb,fill);
        assert(!memcmp(&got,&want,16));
    }
    puts("constant SPU shuffles match reference");
    return 0;
}
