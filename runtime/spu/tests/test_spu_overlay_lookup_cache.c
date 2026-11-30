#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct { unsigned pc; } spu_context;
typedef void (*spu_fn)(spu_context*);
typedef struct spu_reg_entry {
    uint32_t addr;
    spu_fn fn;
    int image_id;
} spu_reg_entry;
#include "spu_overlay_lookup_cache.h"

static void a(spu_context* c) { (void)c; }
static void b(spu_context* c) { (void)c; }
static void d(spu_context* c) { (void)c; }
static spu_fn functions[] = {a,b,d,0};
static spu_reg_entry registry[8192];
static uint32_t count;
static spu_overlay_lookup_entry entries[SPU_OVERLAY_CACHE_SLOTS];
static unsigned walks, reports;
static struct { uint32_t addr; int want, got; } events[2], expected_events[2];

static void append(uint32_t addr, int image, spu_fn fn)
{
    assert(count < sizeof(registry) / sizeof(registry[0]));
    registry[count++] = (spu_reg_entry){addr, fn, image};
}
static const spu_reg_entry* lookup(uint32_t addr, int image)
{
    ++walks;
    for (unsigned i = 0; i < count; ++i)
        if (registry[i].addr == addr && (!image || !registry[i].image_id || registry[i].image_id == image))
            return &registry[i];
    return 0;
}
static void report(uint32_t addr, int want, int got)
{
    assert(reports < 2);
    events[reports].addr = addr;
    events[reports].want = want;
    events[reports++].got = got;
}
static spu_fn old_lookup(uint32_t addr, int image)
{
    const spu_reg_entry* e = lookup(addr, image);
    if (e && e->image_id != image) report(addr, image, e->image_id);
    return e ? e->fn : 0;
}
static spu_fn old_pair(uint32_t addr, int overlay, int base)
{
    spu_fn fn = overlay ? old_lookup(addr, overlay) : 0;
    if (!fn) fn = old_lookup(addr, base);
    return fn;
}
static unsigned compare(uint32_t addr, int overlay, int base)
{
    reports = 0;
    spu_fn expected = old_pair(addr, overlay, base);
    const unsigned n = reports;
    memcpy(expected_events, events, sizeof(events));
    reports = 0;
    unsigned before = walks;
    spu_fn got = spu_overlay_lookup_cached(entries, count + 1u, addr, overlay, base, lookup, report);
    assert(expected == got && n == reports);
    for (unsigned i = 0; i < reports; ++i) {
        assert(events[i].addr == expected_events[i].addr);
        assert(events[i].want == expected_events[i].want);
        assert(events[i].got == expected_events[i].got);
    }
    return walks - before;
}
static uint32_t rng = 0x95a4f71bu;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

int main(void)
{
    assert(compare(0x100, 7, 8) == 2);
    assert(compare(0x100, 7, 8) == 0); /* negative memo */
    append(0x100, 8, b);
    assert(compare(0x100, 7, 8) == 2); /* generation invalidates miss */
    assert(compare(0x100, 7, 8) == 0);
    append(0x100, 7, a);
    assert(compare(0x100, 7, 8) == 1); /* overlay now wins */
    assert(compare(0x100, 7, 8) == 0);
    append(0x104, 0, d); /* earlier wildcard wins, diagnostics never memoized */
    append(0x104, 7, a);
    assert(compare(0x104, 7, 8) == 1 && reports == 1);
    assert(compare(0x104, 7, 8) == 1 && reports == 1);
    append(0x108, 0, 0); /* overlay AND base diagnostics with NULL */
    append(0x108, 8, b);
    assert(compare(0x108, 7, 8) == 2 && reports == 2);
    assert(compare(0x108, 7, 8) == 2 && reports == 2);
    append(0x10c, 7, 0); /* exact NULL must fall through */
    append(0x10c, 8, b);
    assert(compare(0x10c, 7, 8) == 2);
    assert(compare(0x10c, 7, 8) == 0);
    append(0x110, 8, d); /* image 0 lookup wildcard reports */
    assert(compare(0x110, 0, 0) == 1 && reports == 1);
    assert(compare(0x110, 0, 0) == 1 && reports == 1);
    /* Same PC, distinct images, collisions, later registrations and
     * both positive and negative entries. Compare ordered report events. */
    unsigned avoided = 0;
    for (unsigned n = 0; n < 200000; ++n) {
        if (n % 47u == 0) {
            uint32_t addr = 0x1000u + (rnd() & 127u) * 4u;
            int image = (int)(rnd() % 17u);
            append(addr, image, functions[rnd() & 3u]);
        }
        uint32_t addr = 0x1000u + (rnd() & 127u) * 4u;
        int overlay = (int)(rnd() % 17u), base = (int)(rnd() % 17u);
        compare(addr, overlay, base);
        if (!(n & 15u)) avoided += compare(addr, overlay, base) == 0;
    }
    assert(avoided > 0);
    /* Repeated exact base fallback while an overlay is resident. */
    append(0x8000, 8, b);
    unsigned actual = 0;
    for (unsigned i = 0; i < 4096; ++i) actual += compare(0x8000, 7, 8);
    assert(actual == 2);
    printf("overlay lookup: 212500 randomized comparisons; %u cached repeat lookups; fallback registry calls 8192 -> %u\n", avoided, actual);
    return 0;
}
