#define RSX_TEXTURE_REGISTRY_CAP 64u
#include "../libs/video/rsx_texture_registry.h"
#include <assert.h>
#include <stdio.h>
static uint32_t seed=0x123abc67u;
static uint32_t rnd(void) {seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static rsx_texture_key key(uint32_t id,uint32_t mips)
{
    rsx_texture_key k={id&1u,0x8000u+id*128u,0x85u,64,64,256,0xAAE4,0,1,mips};
    return k;
}
int main(void) {
    rsx_texture_registry r={0};
    rsx_texture_key keys[RSX_TEXTURE_REGISTRY_CAP]={0};
    uint64_t age[RSX_TEXTURE_REGISTRY_CAP]={0};
    unsigned n=0;
    for(uint64_t t=1;t<=200000;t++) {
        rsx_texture_key k=key(rnd()%256u,1u+rnd()%4u);
        int expected=-1;
        for(unsigned i=0;i<n;i++) if(rsx_texture_key_equal(&keys[i],&k)) {expected=(int)i;break;}
        int got=rsx_texture_registry_find(&r,&k);
        assert(got==expected);
        if(got<0) {
            unsigned slot=n;
            if(n==RSX_TEXTURE_REGISTRY_CAP) {
                slot=0;
                for(unsigned i=1;i<n;i++) if(age[i]<age[slot]) slot=i;
                assert(rsx_texture_registry_oldest(&r)==(int)slot);
                rsx_texture_key old=keys[slot];
                /* Simulate a failed GPU allocation: no registry mutation. */
                if((t%13)==0) {
                    assert(rsx_texture_registry_find(&r,&old)==(int)slot);
                    continue;
                }
                rsx_texture_registry_replace(&r,slot,&k);
                assert(rsx_texture_registry_find(&r,&old)==-1);
            } else {
                rsx_texture_registry_replace(&r,slot,&k);
                ++n;
            }
            keys[slot]=k; got=(int)slot;
        } else rsx_texture_registry_touch(&r,(unsigned)got);
        age[got]=t;
        assert(rsx_texture_registry_find(&r,&k)==got);
        if((t%97)==0) for(unsigned i=0;i<n;i++)
            assert(rsx_texture_registry_find(&r,&keys[i])==(int)i);
    }
    rsx_texture_registry m={0};
    rsx_texture_key a=key(42,1),b=key(42,2);
    rsx_texture_registry_replace(&m,0,&a);
    rsx_texture_registry_replace(&m,1,&b);
    assert(rsx_texture_registry_find(&m,&a)==0 && rsx_texture_registry_find(&m,&b)==1);
    assert(rsx_texture_registry_oldest(&m)==0);
    rsx_texture_registry_touch(&m,0);
    assert(rsx_texture_registry_oldest(&m)==1);
    puts("PASS: exact texture keys, mip identity and LRU differential");
    return 0;
}
