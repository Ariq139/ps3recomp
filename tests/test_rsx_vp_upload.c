#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../libs/video/rsx_vp_upload.h"

typedef struct { uint8_t bytes[16384]; uint32_t cursor, used; int dirty; } Program;
static uint32_t rng = 0x27c549abu;
static uint32_t next(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng;
}
static void scalar(Program* p, const uint8_t* src, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t w = p->cursor;
        if (w + 4u <= sizeof(p->bytes)) {
            const uint8_t b[4] = {src[i*4+3], src[i*4+2], src[i*4+1], src[i*4]};
            if (memcmp(p->bytes + w, b, 4)) {
                memcpy(p->bytes + w, b, 4); p->dirty = 1;
            }
            p->cursor = w + 4;
            if (p->cursor > p->used) {p->used = p->cursor; p->dirty = 1;}
        }
    }
}
int main(void)
{
    Program a = {0}, b = {0};
    unsigned taken = 0, unchanged = 0;
    for (unsigned i = 0; i < 100000; ++i) {
        uint8_t raw[129]; uint8_t* src = raw + 1;
        const uint32_t count = i % 3 == 0 ? 32u : 1u + next() % 32u;
        a.cursor = b.cursor = i % 4 == 0 ? 16384u - (next() & 127u) : next() % 16500u;
        a.dirty = b.dirty = i % 3 == 0;
        if (i % 5 == 0) a.used = b.used = next() % 16385u;
        const int fit = a.cursor <= sizeof(a.bytes) && count*4u <= sizeof(a.bytes)-a.cursor;
        for (unsigned j = 0; j < count*4u; ++j)
            src[j] = (i % 2 && fit) ? a.bytes[a.cursor + (j & ~3u) + (3u - (j & 3u))] : (uint8_t)next();
        const int was_dirty = a.dirty;
        const int fast = rsx_vp_upload_words(a.bytes, sizeof(a.bytes), &a.cursor, &a.used, &a.dirty, src, count);
        assert(fast == (fit && count == 32));
        if (!fast) {
            assert(!memcmp(&a, &b, sizeof(a)));
            scalar(&a, src, count);
        } else { ++taken; unchanged += !was_dirty && !a.dirty; }
        scalar(&b, src, count);
        assert(!memcmp(&a, &b, sizeof(a)));
    }
    assert(taken && unchanged);
    uint8_t src[128] = {0};
    a.cursor = UINT32_MAX - 1; b = a;
    assert(!rsx_vp_upload_words(a.bytes, sizeof(a.bytes), &a.cursor, &a.used, &a.dirty, src, 32));
    assert(!memcmp(&a, &b, sizeof(a)));
    puts("VP upload: 100000 full-state comparisons, unchanged runs and invalid cursor passed");
    return 0;
}
