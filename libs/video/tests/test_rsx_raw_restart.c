#include "../rsx_vertex_raw.h"
#include <assert.h>
#include <stdio.h>

/* Independent CPU reference: emit the segment as triangles first, then
 * rotate each triangle for D3D12 flat shading. Marker checks precede rebasing. */
static void reference_triangle(u32* out, u32* total, u32 a, u32 b, u32 c,
                               u32 base, int flat)
{
    if (flat) { u32 tmp = c; c = b; b = a; a = tmp; }
    out[(*total)++] = (a + base) & 0xFFFFFu;
    out[(*total)++] = (b + base) & 0xFFFFFu;
    out[(*total)++] = (c + base) & 0xFFFFFu;
}

static u32 reference(const u32* raw, u32 count, u32 marker, u32 primitive,
                     u32 base, int flat, u32* out)
{
    u32 segment[128], n = 0, total = 0;
    for (u32 i = 0; i <= count; ++i) {
        if (i < count && raw[i] != marker) { segment[n++] = raw[i]; continue; }
        if (primitive == RSX_PRIMITIVE_TRIANGLES) {
            for (u32 j = 0; j + 2 < n; j += 3)
                reference_triangle(out, &total, segment[j], segment[j+1], segment[j+2], base, flat);
        } else if (primitive == RSX_PRIMITIVE_QUADS) {
            for (u32 j = 0; j + 3 < n; j += 4) {
                reference_triangle(out, &total, segment[j], segment[j+1], segment[j+2], base, flat);
                reference_triangle(out, &total, segment[j], segment[j+2], segment[j+3], base, flat);
            }
        } else if (primitive == RSX_PRIMITIVE_TRIANGLE_FAN) {
            for (u32 j = 1; j + 1 < n; ++j)
                reference_triangle(out, &total, segment[0], segment[j], segment[j+1], base, flat);
        } else {
            for (u32 j = 0; j + 2 < n; ++j)
                reference_triangle(out, &total, segment[j], segment[j+1+(j&1)], segment[j+2-(j&1)], base, flat);
        }
        n = 0;
    }
    return total;
}

int main(void)
{
    const u8 be16[] = {0xff, 0xff, 0x00, 0x02};
    const u8 be32[] = {0xff, 0xff, 0xff, 0xff, 0x00, 0x10, 0x00, 0x00};
    assert(rsx_raw_restart_index_be(be16, 2) == 0xffffu);
    assert(rsx_raw_restart_index_be(be16+2, 2) == 2);
    assert(rsx_raw_restart_index_be(be32, 4) == 0xffffffffu);
    assert(rsx_raw_restart_index_be(be32+4, 4) == 0x100000u);
    const u32 prims[] = {RSX_PRIMITIVE_TRIANGLES, RSX_PRIMITIVE_QUADS,
                         RSX_PRIMITIVE_TRIANGLE_STRIP, RSX_PRIMITIVE_TRIANGLE_FAN};
    u32 input[128], expected[384], actual[384], seed = 0x33ee0021u;
    unsigned cases = 0;
    for (unsigned run = 0; run < 1024; ++run) {
        const u32 marker = run & 1u ? 0xffffu : 0xffffffffu;
        const u32 count = run % 128u;
        const u32 base = run * 1234567u;
        for (u32 i = 0; i < count; ++i) {
            seed = seed * 1664525u + 1013904223u;
            /* Include indices that match the marker only AFTER masking. */
            input[i] = (seed & 7u) < (run % 5u) ? marker :
                (i % 7u == 0 ? marker & 0xfffffu : seed);
        }
        for (unsigned p = 0; p < 4; ++p) for (int flat = 0; flat <= 1; ++flat) {
            const u32 n = reference(input, count, marker, prims[p], base, flat, expected);
            u32 measured = 0, emitted = 0;
            assert(rsx_raw_restart_expand(input, count, marker, prims[p], base, flat, NULL, 384, &measured));
            assert(measured == n);
            memset(actual, 0xa5, sizeof(actual));
            assert(rsx_raw_restart_expand(input, count, marker, prims[p], base, flat, actual, n, &emitted));
            assert(emitted == n && !memcmp(actual, expected, n * sizeof(u32)));
            if (n < 384) assert(actual[n] == 0xa5a5a5a5u);
            if (n) assert(!rsx_raw_restart_expand(input, count, marker, prims[p], base, flat, NULL, n-1, &emitted));
            ++cases;
        }
    }
    u32 n = 0;
    assert(!rsx_raw_restart_expand(input, 1, 0xffffu, RSX_PRIMITIVE_LINES, 0, 0, NULL, 384, &n));
    printf("raw primitive restart: %u reference comparisons passed\n", cases);
    return 0;
}
