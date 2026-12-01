#include "rsx_raw_upload_cache.h"
#include <assert.h>
#include <stdio.h>

static rsx_raw_upload_cache cache;
static u8 guest[262144], upload[1048576], expected[1024];
static const u32 vertices[4] = {4,5,6,7};
static const u32 indices[6] = {0,1,2,0,2,3};
static u32 cursor;

static rsx_raw_vertex_plan plan_for(u32 source)
{
    rsx_raw_vertex_plan plan = {0};
    plan.header[1] = 4;
    plan.range_count = 1;
    plan.ranges[0] = (rsx_raw_vertex_range){source, 64, RSX_RAW_VERTEX_HEADER_BYTES + 16u};
    plan.bytes = plan.ranges[0].destination + plan.ranges[0].size;
    return plan;
}

static int submit(const rsx_raw_vertex_plan* plan, int assoc, u32* owner)
{
    const u32 bytes = plan->bytes + 32u;
    assert(cursor + bytes <= sizeof(upload) && bytes <= sizeof(expected));
    rsx_raw_upload_write_packet(plan, vertices, indices, 6, guest, expected, bytes);
    const int hit = rsx_raw_upload_reuse_mode(&cache, plan, vertices, indices, 6,
        guest, cursor, upload + cursor, owner, assoc);
    if (hit) assert(*owner < cursor);
    else { assert(*owner == cursor); cursor += bytes; }
    assert(!memcmp(upload + *owner, expected, bytes));
    return hit;
}

int main(void)
{
    const u32 capacities[] = {16,32,64,17,0,64,16};
    for (u32 i = 0; i < sizeof(guest); ++i) guest[i] = (u8)(i * 37u);
    unsigned comparisons = 0;
    for (unsigned mode = 0; mode < 2; ++mode) {
        for (unsigned c = 0; c < sizeof(capacities)/sizeof(capacities[0]); ++c) {
            rsx_raw_upload_configure(&cache, capacities[c]);
            const u32 slots = capacities[c] == 32 || capacities[c] == 64 ? capacities[c] : 16;
            assert(rsx_raw_upload_slots(&cache) == slots);
            u32 filled[RSX_RAW_UPLOAD_CACHE_MAX_SLOTS] = {0};
            rsx_raw_vertex_plan plans[RSX_RAW_UPLOAD_CACHE_MAX_SLOTS];
            u32 n = 0, owner;
            cursor = 0;
            /* Construct a working set filling every direct slot or both
             * ways of every associative set; no accidental conflicts. */
            for (u32 src = 0; src < sizeof(guest) - 64 && n < slots; ++src) {
                rsx_raw_vertex_plan p = plan_for(src);
                const u32 hash = rsx_raw_upload_hash(&p, 6);
                const u32 bucket = mode ? rsx_raw_upload_set_count(hash, slots) : hash & (slots - 1u);
                if (filled[bucket] >= (mode ? 2u : 1u)) continue;
                ++filled[bucket]; plans[n++] = p;
                assert(!submit(&p, mode, &owner)); ++comparisons;
            }
            assert(n == slots);
            for (u32 i = 0; i < n; ++i) { assert(submit(&plans[i], mode, &owner)); ++comparisons; }
            assert(rsx_raw_upload_snapshot_bytes(&cache) <= (u64)slots * RSX_RAW_UPLOAD_CACHE_MAX_BYTES);
            /* Changed guest bytes publish a different packet and do not
             * overwrite the previously recorded upload. */
            u32 old;
            assert(submit(&plans[0], mode, &old)); ++comparisons;
            const u32 src = plans[0].ranges[0].source;
            const u32 dest = plans[0].ranges[0].destination;
            const u8 saved = guest[src];
            guest[src] ^= 0xff;
            assert(!submit(&plans[0], mode, &owner)); ++comparisons;
            assert(owner != old && upload[old + dest] == saved);
            guest[src] = saved;
            rsx_raw_upload_reset(&cache);
            assert(!submit(&plans[0], mode, &owner)); ++comparisons;
        }
    }
    rsx_raw_upload_destroy(&cache);
    assert(rsx_raw_upload_snapshot_bytes(&cache) == 0 && rsx_raw_upload_slots(&cache) == 16);
    printf("raw cache capacity: %u exact packet comparisons passed\n", comparisons);
    return 0;
}
