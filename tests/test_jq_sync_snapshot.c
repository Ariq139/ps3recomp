#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint64_t tag_serial; } JqTask;
typedef struct { JqTask* tag_tail[32]; uint32_t pending_tag_mask; } JqState;
#include "../libs/spurs/jq_sync_snapshot.h"

static uint32_t rng = 0x812457abu;
static uint32_t next(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng;
}

int main(void)
{
    for (unsigned trial = 0; trial < 40000; ++trial) {
        JqState q = {0};
        JqTask tails[32];
        uint64_t submitted[32], old[32], targets[32] = {0};
        uint32_t selected = next();
        if (trial % 3 == 0) selected = 1u << (next() & 31u);
        for (unsigned t = 0; t < 32; ++t) {
            old[t] = submitted[t] = 1000u + (next() & 255u);
            if (next() & 1u) {
                tails[t].tag_serial = submitted[t] - (next() & 63u);
                q.tag_tail[t] = &tails[t];
                q.pending_tag_mask |= 1u << t;
            }
        }
        const uint32_t mask = jq_snapshot_pending(&q, selected, targets);
        assert(mask == (selected & q.pending_tag_mask));
        for (unsigned t = 0; t < 32; ++t) {
            if (mask & (1u << t)) assert(targets[t] == tails[t].tag_serial);
            else assert(targets[t] == 0);
            /* Sample remaining old work and post-snapshot admissions. The
             * gap after a pending tail contains only already-retired jobs. */
            for (unsigned j = 0; j < 12; ++j) {
                const uint64_t serial = j & 1u ? submitted[t] + 1u + j :
                    q.tag_tail[t] ? tails[t].tag_serial - j : submitted[t] + 1u + j;
                const int a = !!(selected & (1u << t)) && serial <= old[t];
                const int b = !!(mask & (1u << t)) && serial <= targets[t];
                assert(a == b);
            }
        }
    }
    puts("JQ snapshot: 40000 randomized tag sets and post-snapshot admissions passed");
    return 0;
}
