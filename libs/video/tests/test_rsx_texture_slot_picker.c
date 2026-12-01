#include "rsx_texture_slot_picker.h"
#include <assert.h>
#include <stdio.h>

#define N RSX_TEXTURE_SLOT_PICKER_CAPACITY
static uint32_t rng = 0xa8479253u;
static uint32_t random_u32(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

typedef struct { uint64_t age; int res, used; } slot;
static int baseline(const slot* s)
{
    int empty = -1, lru = -1;
    for (unsigned i = 0; i < N; ++i) {
        if (!s[i].res && empty < 0) empty = (int)i;
        if (!s[i].used && (lru < 0 || s[i].age < s[lru].age)) lru = (int)i;
    }
    return empty >= 0 ? empty : lru;
}

static int select_slot(rsx_texture_slot_picker* p, const slot* s)
{
    int i;
    while ((i = rsx_texture_slot_picker_peek(p)) >= 0) {
        if (!s[i].res || !s[i].used) return i;
        rsx_texture_slot_picker_pop(p);
    }
    return -1;
}

int main(void)
{
    slot s[N];
    rsx_texture_slot_picker p;
    unsigned checks = 0;
    for (unsigned batch = 0; batch < 512; ++batch) {
        rsx_texture_slot_picker_reset(&p);
        for (unsigned i = 0; i < N; ++i) {
            s[i].res = (batch & 1u) || (random_u32() & 3u);
            s[i].age = random_u32() & 255u; /* intentional ties */
            s[i].used = s[i].res && (random_u32() & 3u) == 0;
            if (!s[i].res || !s[i].used)
                rsx_texture_slot_picker_add(&p, i, s[i].age, !s[i].res);
        }
        for (unsigned n = 0; n < N + 1; ++n) {
            const int expected = baseline(s), actual = select_slot(&p, s);
            assert(actual == expected);
            ++checks;
            if (actual < 0) break;
            /* Successful upload changes the chosen slot's priority, and hits
             * can independently consume any other resident slot. The heap
             * keeps the frozen keys, not the modified current priorities. */
            s[actual] = (slot){UINT64_MAX - n, 1, 1};
            unsigned hit = random_u32() % N;
            if (s[hit].res) { s[hit].used = 1; s[hit].age = UINT64_MAX; }
        }
        assert(select_slot(&p, s) < 0);
    }
    printf("texture picker: %u exact selection comparisons passed\n", checks);
    return 0;
}
