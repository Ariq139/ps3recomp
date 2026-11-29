#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Minimal fixture supplies only the fields read by the production helpers. */
typedef struct spu_context {
    int image_id, resident_ovl, resident_task;
    uint32_t dcache_residency;
    int32_t reloc_delta;
    struct { int image_id; } resident_code[4];
    unsigned coh_holder_slot;
} spu_context;
typedef void (*spu_lifted_fn)(spu_context*);
#include "../runtime/spu/spu_dcache_policy.h"
#include "../runtime/spu/spu_coh_holder_index.h"

static void fn(spu_context* c) {(void)c;}
static void test_dcache(void)
{
    spu_context c={0};
    spu_dcache_ent e={0};
    c.image_id=77;
    assert(!spu_dcache_matches(&e,&c,1,0x100,5,5));
    spu_dcache_store(&e,&c,1,0x100,5,NULL,0,1);
    assert(!spu_dcache_matches(&e,&c,1,0x100,5,1));
    spu_dcache_store(&e,&c,1,0x100,5,NULL,0,5);
    assert(spu_dcache_matches(&e,&c,1,0x100,5,5) && !e.fn && !e.reloc);
    assert(!spu_dcache_matches(&e,&c,1,0x100,5,1));
    assert(!spu_dcache_matches(&e,&c,1,0x100,6,5));
    assert(!spu_dcache_matches(&e,&c,2,0x100,5,5));
    assert(!spu_dcache_matches(&e,&c,1,0x104,5,5));
    c.resident_ovl=3; assert(!spu_dcache_matches(&e,&c,1,0x100,5,5)); c.resident_ovl=0;
    c.resident_task=4; assert(!spu_dcache_matches(&e,&c,1,0x100,5,5)); c.resident_task=0;
    c.image_id=78; assert(!spu_dcache_matches(&e,&c,1,0x100,5,5)); c.image_id=77;
    for (unsigned i=0;i<4;++i) {
        c.resident_code[i].image_id=9;
        assert(!spu_dcache_matches(&e,&c,1,0x100,5,5));
        spu_dcache_ent other={0};
        spu_dcache_store(&other,&c,1,0x100,5,NULL,0,5);
        assert(!other.id);
        c.resident_code[i].image_id=0;
    }
    ++c.dcache_residency;
    assert(!spu_dcache_matches(&e,&c,1,0x100,5,5));
    c.reloc_delta=0x200;
    spu_dcache_store(&e,&c,1,0x100,6,fn,1,1);
    assert(spu_dcache_matches(&e,&c,1,0x100,6,1) && e.fn==fn && e.reloc && e.reloc_delta==0x200);
    spu_dcache_invalidate(&e);
    assert(!spu_dcache_matches(&e,&c,1,0x100,6,5));
}
static uint32_t seed=82139;
static uint32_t next(void) {seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static void test_holders(void)
{
    spu_context contexts[128]={0};
    spu_context* holders[128];
    unsigned n=0;
    for (unsigned trial=0;trial<40000;++trial) {
        spu_context* c=&contexts[next()%128];
        /* Simulate a reset or stale hint. The pointer check must fall back. */
        if (!(next()%7)) c->coh_holder_slot=next()%160;
        unsigned expected=0;
        while (expected<n && holders[expected]!=c) ++expected;
        unsigned found=spu_coh_holder_find(holders,n,c,1);
        assert(found==expected);
        assert(spu_coh_holder_find(holders,n,c,0)==expected);
        if (found==n) spu_coh_holder_insert(holders,&n,c,1);
        else if (next()&1) {spu_coh_holder_remove(holders,&n,found,1);c->coh_holder_slot=0;}
        for (unsigned i=0;i<n;++i) {
            assert(spu_coh_holder_find(holders,n,holders[i],1)==i);
            assert(holders[i]->coh_holder_slot==i+1);
        }
    }
    while(n) spu_coh_holder_remove(holders,&n,0,1);
}
int main(void) {test_dcache();test_holders();puts("SPU cache and holder index policies passed");return 0;}
