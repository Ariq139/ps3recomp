#include "rsx_raw_upload_cache.h"
#include <assert.h>
#include <stdio.h>

static u32 resolve(int local, u32 offset) { (void)local; return offset; }
static u8 guest[65536], upload[65536], expected[8192];
static rsx_raw_upload_cache cache;
static rsx_state state;

static u32 submit(const rsx_raw_vertex_plan* plan, const u32* ids,
    const u32* indices, u32 n, u32* cursor, int mode, unsigned* hits)
{
    const u32 bytes = plan->bytes + ((n * 4u + 15u) & ~15u);
    u32 owner = 0;
    assert(*cursor + bytes <= sizeof(upload));
    rsx_raw_upload_write_packet(plan, ids, indices, n, guest, expected, bytes);
    const int hit = rsx_raw_upload_reuse_mode(&cache, plan, ids, indices, n, guest,
        *cursor, upload + *cursor, &owner, mode);
    if (hit) {
        ++*hits;
        assert(owner < *cursor);
    } else {
        assert(owner == *cursor);
        *cursor += bytes;
    }
    assert(!memcmp(upload + owner, expected, bytes));
    return owner;
}

static void test_collision(int mode)
{
    const u32 ids[] = {4,5,6,7};
    const u32 a[] = {0,1,2,0,2,3}, b[] = {0,2,1,0,3,2}, c[] = {1,2,3,1,3,0};
    rsx_raw_vertex_plan plan;
    assert(rsx_raw_vertex_prepare(&state, 1, ids, 4, sizeof(expected), resolve, &plan));
    u32 cursor = 0;
    unsigned hits = 0;
    rsx_raw_upload_reset(&cache);
    cache.secondary_hits = 0;
    const u32 first = submit(&plan, ids, a, 6, &cursor, mode, &hits);
    const u32 second = submit(&plan, ids, b, 6, &cursor, mode, &hits);
    assert(first != second);
    const u32 third = submit(&plan, ids, a, 6, &cursor, mode, &hits);
    if (mode) {
        assert(third == first && hits == 1 && cache.secondary_hits == 1);
        /* A is MRU. C must evict B; A remains reusable. */
        submit(&plan, ids, c, 6, &cursor, mode, &hits);
        assert(submit(&plan, ids, a, 6, &cursor, mode, &hits) == first);
        assert(submit(&plan, ids, b, 6, &cursor, mode, &hits) != second);
    } else {
        assert(third != first && hits == 0);
    }

    /* Guest bytes, attribute constants, IDs and indices remain exact keys.
     * Old GPU packets must remain intact when a cache entry is replaced. */
    const u8 saved = guest[plan.ranges[0].source];
    guest[plan.ranges[0].source] ^= 0xffu;
    const u32 changed = submit(&plan, ids, a, 6, &cursor, mode, &hits);
    assert(changed != first && upload[first + plan.ranges[0].destination] == saved);
    guest[plan.ranges[0].source] = saved;
    submit(&plan, ids, a, 6, &cursor, mode, &hits);
    const u32 altered_ids[] = {4,6,6,7};
    submit(&plan, altered_ids, a, 6, &cursor, mode, &hits);
    plan.attributes[2][8] ^= 1u;
    submit(&plan, altered_ids, a, 6, &cursor, mode, &hits);
    rsx_raw_upload_reset(&cache);
    const unsigned before = hits;
    submit(&plan, altered_ids, a, 6, &cursor, mode, &hits);
    assert(hits == before);
    printf("raw upload mode %d: %u hits, %u published bytes\n", mode, hits, cursor);
}

static void test_bounds(void)
{
    u32 seed = 0x12345678u;
    for (unsigned run = 0; run < 2048; ++run) {
        u32 src[96], a[96], b[96], dense_a[96], dense_b[96];
        const u32 count = 1 + run % 96u;
        const u32 span = run % 2u ? 13u : 101u;
        const u32 capacity = run % 4u == 0 ? 64u :
            run % 4u == 1 ? 880u : run % 4u == 2 ? 2048u : sizeof(expected);
        for (u32 i = 0; i < count; ++i) {
            seed = seed * 1664525u + 1013904223u;
            src[i] = 4u + seed % span;
        }
        for (int indexed = 0; indexed <= 1; ++indexed) for (int simd = 0; simd <= 1; ++simd) {
            memcpy(a, src, count * 4u);
            memcpy(b, src, count * 4u);
            rsx_raw_vertex_plan old_plan, new_plan;
            int old = indexed && rsx_raw_vertex_indexed_prepare_simd(&state, 1, a,
                count, dense_a, capacity, resolve, &old_plan, simd) ? 2 :
                rsx_raw_vertex_prepare(&state, 1, a, count, capacity, resolve, &old_plan);
            const int got = rsx_raw_vertex_prepare_best(&state, 1, b, count, dense_b,
                capacity, resolve, &new_plan, indexed, simd);
            assert(old == got && !memcmp(a, b, count * 4u));
            if (got) assert(!memcmp(&old_plan, &new_plan, sizeof(old_plan)));
            if (got == 2) assert(!memcmp(dense_a, dense_b, new_plan.header[1] * 4u));
        }
    }
    puts("shared bounds: 8192 original-path comparisons passed");
}

int main(void)
{
    for (u32 i = 0; i < sizeof(guest); ++i) guest[i] = (u8)(i * 37u);
    state.vertex_attribs[0].enabled = 1;
    state.vertex_attribs[0].type = 2;
    state.vertex_attribs[0].size = 4;
    state.vertex_attribs[0].stride = 16;
    state.vertex_attribs[0].offset = 1024;
    test_collision(0);
    test_collision(1);
    test_bounds();
    rsx_raw_upload_destroy(&cache);
    return 0;
}
