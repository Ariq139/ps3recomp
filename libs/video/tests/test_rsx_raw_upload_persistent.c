#include "rsx_raw_upload_cache.h"
#include <assert.h>
#include <stdio.h>

#define HALF_BYTES 65536u
static rsx_raw_upload_cache cache[2];
static u8 guest[65536], upload[2][HALF_BYTES], expected[1024];
static u32 cursor, half, checks, prior_hits, current_hits;
static const u32 vertices[4] = {4,5,6,7};
static const u32 indices[6] = {0,1,2,0,2,3};
static uint32_t rng = 0x7ac9316bu;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static rsx_raw_vertex_plan plan_for(u32 source)
{
    rsx_raw_vertex_plan p = {0};
    p.header[1] = 4;
    p.range_count = 1;
    p.ranges[0] = (rsx_raw_vertex_range){source, 64, RSX_RAW_VERTEX_HEADER_BYTES + 16u};
    p.bytes = p.ranges[0].destination + p.ranges[0].size;
    return p;
}
static int submit(u32 source, int assoc)
{
    const rsx_raw_vertex_plan p = plan_for(source);
    const u32 bytes = p.bytes + 32u;
    u32 owner;
    assert(cursor + bytes <= HALF_BYTES && bytes <= sizeof(expected));
    rsx_raw_upload_write_packet(&p, vertices, indices, 6, guest, expected, bytes);
    const int hit = rsx_raw_upload_reuse_mode(&cache[half], &p, vertices, indices, 6,
        guest, cursor, upload[half] + cursor, &owner, assoc);
    if (hit == RSX_RAW_UPLOAD_CURRENT) { assert(owner < cursor); ++current_hits; }
    else {
        assert(owner == cursor);
        if (hit == RSX_RAW_UPLOAD_PRIOR) ++prior_hits;
        cursor += bytes;
    }
    assert(!memcmp(upload[half] + owner, expected, bytes));
    ++checks;
    return hit;
}
static void begin(unsigned which)
{
    half = which; cursor = 0;
    rsx_raw_upload_rollover(&cache[half]); /* simulated completed fence */
}
int main(void)
{
    for (u32 i = 0; i < sizeof(guest); ++i) guest[i] = (u8)rnd();
    for (int assoc = 0; assoc <= 1; ++assoc) {
        for (unsigned slots = 16; slots <= 64; slots *= 2) {
            rsx_raw_upload_configure(&cache[0], slots);
            rsx_raw_upload_configure(&cache[1], slots);
            begin(0); assert(!submit(0, assoc)); assert(submit(0, assoc) == RSX_RAW_UPLOAD_CURRENT);
            begin(1); assert(!submit(0, assoc));
            begin(0); assert(submit(0, assoc) == RSX_RAW_UPLOAD_PRIOR);
            begin(1); guest[0] ^= 1; assert(!submit(0, assoc));
            begin(0); assert(!submit(0, assoc));
            /* Previous packet at a nonmatching cursor may have been overwritten
             * by a different CPU upload. No prior reuse in that case. */
            begin(0); memset(upload[0], 0x55, 16); cursor = 16;
            assert(!submit(0, assoc));
            /* Unused prior identities expire at the next rollover. */
            begin(0); begin(0); assert(!submit(0, assoc));
            /* Ambiguous reset must invalidate all retained identities. */
            rsx_raw_upload_reset(&cache[0]); cursor = 0; assert(!submit(0, assoc));
            for (unsigned frame = 0; frame < 1000; ++frame) {
                begin(frame & 1u);
                for (unsigned draw = 0; draw < 24; ++draw) {
                    if (rnd()%13u == 0) { /* unrelated CPU upload */
                        const unsigned n = 16u*(1u+rnd()%4u);
                        memset(upload[half]+cursor, 0xa5, n); cursor += n;
                    }
                    const u32 src = (draw%6u)*128u;
                    if (rnd()%19u == 0) guest[src+rnd()%64u] ^= 1;
                    submit(src, assoc);
                }
            }
        }
    }
    rsx_raw_upload_destroy(&cache[0]); rsx_raw_upload_destroy(&cache[1]);
    assert(prior_hits && current_hits);
    printf("persistent raw: %u exact packet checks, %u prior and %u current hits\n", checks, prior_hits, current_hits);
    return 0;
}
