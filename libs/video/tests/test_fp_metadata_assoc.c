#include "../rsx_fp_metadata_cache.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Alignas(16) u8 programs[1024*1024];
static rsx_fp_metadata_cache cache;

static void put_word(u8* p,u32 h)
{
    u32 be=(h<<16)|(h>>16);
    p[0]=(u8)(be>>24);p[1]=(u8)(be>>16);p[2]=(u8)(be>>8);p[3]=(u8)be;
}
static void program(u8* p,u32 value)
{
    const u32 swz=(1u<<11)|(2u<<13)|(3u<<15);
    const u32 exec=(7u<<18)|(1u<<23)|(2u<<25)|(3u<<27);
    put_word(p, (4u<<24)|(15u<<9)|1u);
    put_word(p+4, swz|exec);
    put_word(p+8, 2u|swz);
    put_word(p+12, swz);
    put_word(p+16,value);
    put_word(p+20,0);
    put_word(p+24,0);
    put_word(p+28,0x3f800000u);
}
static unsigned bucket(const u8* p)
{
    uintptr_t k=(uintptr_t)p>>4;
    return (unsigned)(k^(k>>9)^(k>>19))&31u;
}
int main(void)
{
    const char* e=getenv("RSX_FP_METADATA_ASSOC");
    const int assoc=e&&!strcmp(e,"1");
    u8* a=programs,*b=NULL;
    for(size_t i=64;i+32<=sizeof programs;i+=64)
        if(bucket(programs+i)==bucket(a) &&
           (((uintptr_t)(programs+i)>>4)&63u)==(((uintptr_t)a>>4)&63u)) {
            b=programs+i;break;
        }
    assert(b);
    program(a,0x3f000000u);program(b,0x3e800000u);
    const rsx_fp_metadata* m=rsx_fp_metadata_get(&cache,a);
    assert(m && m->bytes==32 && m->constants.count==1);
    assert(m->constants.values[0][0]==0x3f000000u);
    const u32 hash=m->hash;
    const rsx_fp_metadata* n=rsx_fp_metadata_get(&cache,b);
    assert(n && n->hash==hash && n->constants.values[0][0]==0x3e800000u);
    if(assoc) assert(m!=n && m->source==a);
    else assert(m==n);
    put_word(a+16,0x3f800000u);
    m=rsx_fp_metadata_get(&cache,a);
    assert(m && m->hash==hash && m->constants.values[0][0]==0x3f800000u);
    put_word(a,(2u<<24)|(15u<<9)|1u);
    m=rsx_fp_metadata_get(&cache,a);
    assert(m && m->hash!=hash && m->constants.count==1);
    n=rsx_fp_metadata_get(&cache,b);
    assert(n && n->hash==hash && n->constants.values[0][0]==0x3e800000u);
    /* Multiple inline constants: changing one payload must not change the
     * other or the instruction hash; a subsequent code change still misses. */
    static _Alignas(16) u8 pair[64];
    program(pair, 0x3f000000u);
    put_word(pair, (4u<<24)|(15u<<9)); /* first instruction is not END */
    program(pair+32, 0x3e800000u);
    m=rsx_fp_metadata_get(&cache,pair);
    assert(m && m->bytes==64 && m->constants.count==2);
    const u32 pair_hash=m->hash;
    put_word(pair+48,0x3f800000u);
    m=rsx_fp_metadata_get(&cache,pair);
    assert(m && m->hash==pair_hash && m->constants.values[0][0]==0x3f000000u &&
           m->constants.values[1][0]==0x3f800000u);
    put_word(pair+16,0x80000000u); /* signed zero must retain its bits */
    m=rsx_fp_metadata_get(&cache,pair);
    assert(m && m->hash==pair_hash && m->constants.values[0][0]==0x80000000u &&
           m->constants.values[1][0]==0x3f800000u);
    puts("FP metadata cache validation, collisions and partial refresh passed");
    return 0;
}
