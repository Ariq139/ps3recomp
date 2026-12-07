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
    const char* e=ps3_opt_env("RSX_FP_METADATA_ASSOC");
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
    /* Code-only PSO / texture readers must validate mutated code and
     * accumulate dirty payloads without returning stale constant values. */
    const char* lazy_env = ps3_opt_env("RSX_FP_METADATA_LAZY_CONSTANTS");
    const int lazy = lazy_env && !strcmp(lazy_env, "1");
    u32 code_hash = 0, bytes = 0, units = ~0u;
    const unsigned long long nonfinite_before = g_rsx_fp_nonfinite_constants;
    const u64 decoded_before = cache.decoded_vectors;
    put_word(pair+16, 0x7fc00001u);
    assert(rsx_fp_metadata_get_code(&cache,pair,&code_hash,&bytes,&units));
    assert(code_hash == pair_hash && bytes == 64 && units == 0);
    if (lazy) {
        assert(g_rsx_fp_nonfinite_constants == nonfinite_before);
        assert(cache.decoded_vectors == decoded_before);
    } else assert(g_rsx_fp_nonfinite_constants == nonfinite_before + 1);
    put_word(pair+48, 0x3f400000u);
    assert(rsx_fp_metadata_get_code(&cache,pair,&code_hash,&bytes,&units));
    assert(code_hash == pair_hash && bytes == 64);
    m = rsx_fp_metadata_get(&cache,pair);
    assert(m && m->hash == pair_hash && m->constants.values[0][0] == 0 &&
           m->constants.values[1][0] == 0x3f400000u && m->dirty_count == 0);
    if (lazy) assert(g_rsx_fp_nonfinite_constants == nonfinite_before + 1);
    const u64 decoded_after = cache.decoded_vectors;
    assert(rsx_fp_metadata_get(&cache,pair)->constants.values[1][0] == 0x3f400000u);
    assert(cache.decoded_vectors == decoded_after);

    /* Cold code-only lookup at the largest supported layout. Check the new
     * structural scanner against the full decoder and old hash entry point. */
    static _Alignas(16) u8 maximum[RSX_FP_METADATA_BYTES];
    static rsx_fp_constant_block reference;
    u32 old_offsets[RSX_FP_METADATA_OFFSETS], new_offsets[RSX_FP_METADATA_OFFSETS];
    for (u32 k=0;k<RSX_FP_METADATA_OFFSETS;++k) {
        program(maximum+k*32u, 0x3f000000u+k);
        if (k+1u < RSX_FP_METADATA_OFFSETS)
            put_word(maximum+k*32u, (4u<<24)|(15u<<9));
    }
    assert(rsx_fp_collect_constants_layout(maximum, sizeof(maximum), &reference,
        old_offsets, RSX_FP_METADATA_OFFSETS) == RSX_FP_METADATA_OFFSETS);
    u32 scanned_count=0, scanned_bytes=0, scanned_units=0;
    const u32 scanned_hash=rsx_fp_code_hash_layout(maximum,sizeof(maximum),
        &scanned_bytes,&scanned_units,new_offsets,RSX_FP_METADATA_OFFSETS,&scanned_count);
    assert(scanned_bytes==sizeof(maximum) && scanned_count==RSX_FP_METADATA_OFFSETS);
    assert(scanned_hash==rsx_fp_code_hash_ex(maximum,sizeof(maximum),NULL,NULL));
    assert(!memcmp(old_offsets,new_offsets,sizeof(old_offsets)));
    assert(!rsx_fp_code_hash_layout(maximum,sizeof(maximum),&scanned_bytes,
        &scanned_units,new_offsets,RSX_FP_METADATA_OFFSETS-1u,&scanned_count));
    assert(scanned_bytes==0 && scanned_count==0);
    const u64 cold_before=cache.decoded_vectors;
    assert(rsx_fp_metadata_get_code(&cache,maximum,&code_hash,&bytes,&units));
    if (lazy) assert(cache.decoded_vectors==cold_before);
    m=rsx_fp_metadata_get(&cache,maximum);
    assert(m && m->constants.count==RSX_FP_METADATA_OFFSETS &&
           !memcmp(m->constants.values,reference.values,sizeof(m->constants.values)));
    /* Code mutation changes the key despite any deferred old payloads. */
    put_word(maximum+16,0x3e800000u);
    assert(rsx_fp_metadata_get_code(&cache,maximum,&code_hash,&bytes,&units));
    put_word(maximum,(2u<<24)|(15u<<9));
    m=rsx_fp_metadata_get(&cache,maximum);
    assert(m && m->hash!=code_hash && m->constants.values[0][0]==0x3e800000u);
    /* Derived shader metadata must survive payload-only writes, but
     * instruction changes retire it; the structural key includes its seed. */
    static _Alignas(16) u8 derived[32];
    program(derived,0x3f000000u);
    rsx_fp_metadata* d=rsx_fp_metadata_get_impl(&cache,derived,1);
    assert(d && d->bytes==32);
    rsx_fp_texture_usage usage, oracle;
    assert(rsx_fp_metadata_usage(d,&usage)==rsx_fp_analyze_texture_usage(derived,32,&oracle));
    assert(usage.sampled_units==oracle.sampled_units &&
           usage.gamma_candidates==oracle.gamma_candidates &&
           usage.expand_candidates==oracle.expand_candidates);
    const u64 seed=1469598103934665603ull;
    const u64 structural=rsx_fp_metadata_structural(d,seed);
    assert(structural==rsx_fp_structural_hash(derived,32,seed));
    assert(rsx_fp_metadata_structural(d,seed+1)==rsx_fp_structural_hash(derived,32,seed+1));
    assert(rsx_fp_metadata_structural(d,seed)==structural);
    put_word(derived+16,0x3f800000u);
    d=rsx_fp_metadata_get_impl(&cache,derived,1);
    assert(d && d->usage_state && d->structural_valid);
    assert(d->constants.values[0][0]==0x3f800000u);
    assert(rsx_fp_metadata_structural(d,seed)==structural);
    put_word(derived,(2u<<24)|(15u<<9)|1u);
    d=rsx_fp_metadata_get_impl(&cache,derived,1);
    assert(d && !d->usage_state && !d->structural_valid);
    assert(rsx_fp_metadata_structural(d,seed)==rsx_fp_structural_hash(derived,32,seed));
    assert(rsx_fp_metadata_usage(d,&usage)==rsx_fp_analyze_texture_usage(derived,32,&oracle));
    assert(usage.sampled_units==oracle.sampled_units &&
           usage.gamma_candidates==oracle.gamma_candidates &&
           usage.expand_candidates==oracle.expand_candidates);
    printf("FP metadata: collisions, deferred refresh, max layout passed (%zu-byte entries)\n",
           sizeof(rsx_fp_metadata));
    return 0;
}
