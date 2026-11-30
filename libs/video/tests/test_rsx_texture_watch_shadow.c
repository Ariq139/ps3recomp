#include "rsx_texture_watch_shadow.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define PAGES 16u
#define PAGE 4096u
static uint8_t data[PAGES * PAGE];
static uint64_t gen = 1, last_write[PAGES];
static uint8_t watched[PAGES], pinned[PAGES];
static unsigned arm_calls, check_calls;

static uint64_t arm(uint32_t ea, uint32_t len)
{
    ++arm_calls;
    assert((uint64_t)ea + len <= sizeof(data));
    unsigned first = ea / PAGE, last = (ea + len - 1u) / PAGE;
    for (unsigned i = first; i <= last; ++i) if (pinned[i]) return 0;
    for (unsigned i = first; i <= last; ++i) watched[i] = 1;
    return ++gen;
}
static int clean(uint32_t ea, uint32_t len, uint64_t epoch)
{
    ++check_calls;
    assert((uint64_t)ea + len <= sizeof(data));
    for (unsigned i = ea / PAGE; i <= (ea + len - 1u) / PAGE; ++i)
        if (!watched[i] || last_write[i] > epoch) return 0;
    return 1;
}
static void write_byte(uint32_t ea, uint8_t value)
{
    data[ea] = value;
    watched[ea / PAGE] = 0;
    last_write[ea / PAGE] = ++gen;
}
static uint32_t rng = 0x5d9ab3f1u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

int main(void)
{
    rsx_tex_watch_stamp slot = {0}, pending;
    assert(!rsx_tex_watch_eligible(0, PAGE, 1));
    assert(!rsx_tex_watch_eligible(PAGE, PAGE - 1u, 1));
    assert(!rsx_tex_watch_eligible(PAGE, RSX_TEX_WATCH_MAX_BYTES + 1u, 1));
    assert(!rsx_tex_watch_eligible(PAGE, PAGE, 6));
    assert(!rsx_tex_watch_eligible(UINT32_MAX - PAGE + 2u, PAGE, 1));
    assert(rsx_tex_watch_eligible(UINT32_MAX - PAGE + 1u, PAGE, 1));
    pending = rsx_tex_watch_begin(PAGE, PAGE, 6, arm);
    assert(!pending.epoch && !arm_calls);
    pinned[1] = 1;
    pending = rsx_tex_watch_begin(PAGE, PAGE, 1, arm);
    assert(!pending.epoch);
    pinned[1] = 0;
    pending = rsx_tex_watch_begin(PAGE, PAGE, 1, arm);
    assert(pending.epoch);
    write_byte(PAGE + 5, 4);
    assert(!rsx_tex_watch_publish(&slot, &pending, PAGE, PAGE, clean));
    assert(!slot.epoch);
    pending = rsx_tex_watch_begin(PAGE, PAGE, 1, arm);
    assert(rsx_tex_watch_publish(&slot, &pending, PAGE, PAGE, clean));
    assert(rsx_tex_watch_observe(&slot, PAGE, PAGE, clean) == RSX_TEX_WATCH_CLEAN);
    assert(rsx_tex_watch_observe(&slot, PAGE + 1, PAGE, clean) == RSX_TEX_WATCH_DIRTY);
    assert(rsx_tex_watch_observe(&slot, PAGE, PAGE, clean) == RSX_TEX_WATCH_UNTRACKED);
    unsigned stable = 0, dirty = 0;
    uint8_t snapshot[PAGE * 2];
    for (unsigned i = 0; i < 30000; ++i) {
        const uint32_t ea = PAGE + (rnd() % 12u) * PAGE + (rnd() & 31u);
        const uint32_t len = PAGE + (rnd() & 1023u);
        rsx_tex_watch_clear(&slot); /* replacing an existing resource */
        pending = rsx_tex_watch_begin(ea, len, 1, arm);
        assert(pending.epoch);
        memcpy(snapshot, data + ea, len);
        if (i % 4u == 0) write_byte(ea + rnd() % len, (uint8_t)rnd());
        const int published = rsx_tex_watch_publish(&slot, &pending, ea, len, clean);
        assert(published == (i % 4u != 0));
        if (!published) continue;
        for (unsigned j = 0; j < 8; ++j) {
            if (j == 4 && i % 3u == 0) {
                /* A neighboring watched range can rearm the page, but the
                 * old stamp must still fail because its epoch predates a write. */
                write_byte(ea + len - 1u, (uint8_t)rnd());
                assert(arm(ea, len));
            }
            const rsx_tex_watch_observation ob = rsx_tex_watch_observe(&slot, ea, len, clean);
            if (ob == RSX_TEX_WATCH_CLEAN) {
                assert(!memcmp(snapshot, data + ea, len));
                ++stable;
            } else if (ob == RSX_TEX_WATCH_DIRTY) ++dirty;
            if (j >= 4 && i % 3u == 0) assert(ob != RSX_TEX_WATCH_CLEAN);
        }
    }
    assert(stable && dirty && check_calls);
    printf("texture watch shadow: 30000 captures, %u clean and %u dirty observations\n", stable, dirty);
    return 0;
}
