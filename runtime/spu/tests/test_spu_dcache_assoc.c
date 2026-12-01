#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>

/* Field-compatible context shim: policy reads no other context fields. */
typedef struct {
    uint32_t dcache_residency;
    int image_id, resident_ovl, resident_task;
    int32_t reloc_delta;
    struct { int image_id; } resident_code[4];
} spu_context;
typedef void (*spu_lifted_fn)(spu_context*);
#include "spu_dcache_policy.h"

static void f0(spu_context* c) { (void)c; }
static void f1(spu_context* c) { (void)c; }
static void f2(spu_context* c) { (void)c; }
static void f3(spu_context* c) { (void)c; }
static spu_lifted_fn functions[] = {f0, f1, f2, f3};
static spu_dcache_ent entries[SPU_DCACHE_ENTRIES];
static uint8_t next[SPU_DCACHE_SETS];
static uint32_t rng = 0x7d135e21u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static void reset(void)
{
    memset(entries, 0, sizeof(entries));
    memset(next, 0, sizeof(next));
}

/* A deterministic mock resolver keyed by all relevant context fields.
 * Residency changes whenever the bounded-code ownership changes. */
static spu_lifted_fn resolve(spu_context* c, uint32_t id, uint32_t lsa,
    uint32_t gen, int* reloc)
{
    uint32_t x = id * 23u + lsa / 4u + gen * 7u + c->dcache_residency * 13u +
        (uint32_t)c->image_id * 17u + (uint32_t)c->resident_ovl * 19u +
        (uint32_t)c->resident_task * 29u + (uint32_t)c->resident_code[0].image_id * 31u;
    *reloc = 0;
    if (!(x % 7u)) return NULL;
    if (x & 1u) {
        *reloc = 1;
        c->reloc_delta = (int32_t)(x & 0xffffu) - 32768;
    }
    return functions[(x >> 4) & 3u];
}

static int lookup(spu_context* c, uint32_t id, uint32_t lsa, uint32_t gen, int mode)
{
    spu_context expected = *c;
    int reloc, hit;
    const spu_lifted_fn fn = resolve(&expected, id, lsa, gen, &reloc);
    spu_dcache_ent* e = spu_dcache_probe(entries, next, c, id, lsa, gen, mode, &hit);
    if (hit) {
        assert(e->fn == fn && e->reloc == reloc);
        if (e->reloc) c->reloc_delta = e->reloc_delta;
    } else {
        const spu_lifted_fn actual = resolve(c, id, lsa, gen, &reloc);
        assert(actual == fn);
        if (spu_dcache_store(e, c, id, lsa, gen, actual, reloc, mode))
            spu_dcache_note_store(entries, next, e, mode);
    }
    assert(c->reloc_delta == expected.reloc_delta);
    return hit;
}

static unsigned aligned(int mode)
{
    spu_context c = {0};
    unsigned hits = 0;
    reset();
    for (unsigned i = 0; i < 4096; ++i)
        hits += lookup(&c, 3, 0x100u + (i & 1u) * 2048u, 5, mode | SPU_DCACHE_NEGATIVE);
    return hits;
}

static void collisions(void)
{
    spu_context c = {0};
    const int mode = 1 | SPU_DCACHE_ASSOC | SPU_DCACHE_NEGATIVE;
    uint32_t pc[3]; unsigned n = 0;
    for (uint32_t a = 0; n < 3 && a < 0x40000u; a += 4u)
        if (spu_dcache_set(7, a) == 0) pc[n++] = a;
    assert(n == 3);
    reset();
    assert(!lookup(&c, 7, pc[0], 1, mode));
    assert(!lookup(&c, 7, pc[1], 1, mode));
    assert(lookup(&c, 7, pc[0], 1, mode));
    assert(!lookup(&c, 7, pc[2], 1, mode));
    assert(lookup(&c, 7, pc[0], 1, mode));
    assert(!lookup(&c, 7, pc[1], 1, mode));
    /* Shadow mismatch invalidation must drop only the selected identity. */
    int hit;
    spu_dcache_ent* e = spu_dcache_probe(entries, next, &c, 7, pc[1], 1, mode, &hit);
    assert(hit); spu_dcache_invalidate(e);
    assert(!lookup(&c, 7, pc[1], 1, mode));
    /* A refused negative admission must leave the selected entry and LRU intact. */
    c.resident_code[0].image_id = 1;
    ++c.dcache_residency;
    e = spu_dcache_probe(entries, next, &c, 7, pc[0], 1, mode, &hit);
    assert(!hit);
    const spu_dcache_ent saved = *e;
    const unsigned set = spu_dcache_set(7, pc[0]);
    const uint8_t old_next = next[set];
    assert(!spu_dcache_store(e, &c, 7, pc[0], 1, NULL, 0, mode));
    assert(!memcmp(e, &saved, sizeof(saved)) && next[set] == old_next);
}

int main(void)
{
    unsigned checks = 0;
    for (unsigned mode = 1; mode <= 13; mode += 4) {
        spu_context contexts[4] = {0};
        uint32_t ids[4] = {1, 2, 3, 4}, gen = 1, serial = 4;
        reset();
        for (unsigned n = 0; n < 100000; ++n) {
            const unsigned k = rnd() & 3u;
            spu_context* c = &contexts[k];
            if (!(n % 307u)) ++gen;
            if (!(n % 421u)) { memset(c, 0, sizeof(*c)); ids[k] = ++serial; }
            if (!(n % 59u)) { c->resident_code[0].image_id ^= 1; ++c->dcache_residency; }
            if (!(n % 79u)) c->resident_ovl = (int)(rnd() & 3u);
            if (!(n % 97u)) c->resident_task = (int)(rnd() & 3u);
            if (!(n % 109u)) c->image_id = (int)(rnd() & 3u);
            c->reloc_delta = (int32_t)(rnd() & 0xffffu);
            uint32_t pc = 0x100u + (rnd() & 15u) * 4u + (rnd() & 7u) * 2048u;
            lookup(c, ids[k], pc, gen, (int)mode);
            ++checks;
        }
    }
    const unsigned old = aligned(1), new_hits = aligned(1 | SPU_DCACHE_ASSOC);
    assert(old == 0 && new_hits == 4094);
    collisions();
    printf("SPU dispatch: %u resolver comparisons; aligned trace hits %u -> %u/4096\n", checks, old, new_hits);
    return 0;
}
