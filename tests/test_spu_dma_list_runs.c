#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "../runtime/spu/spu_dma_list_runs.h"

static uint8_t ls[0x40000];
static void word(uint32_t off, uint32_t v)
{
    ls[off] = (uint8_t)(v >> 24); ls[off+1] = (uint8_t)(v >> 16);
    ls[off+2] = (uint8_t)(v >> 8); ls[off+3] = (uint8_t)v;
}
static void entry(uint32_t i, uint32_t size, uint32_t ea)
{
    word(0x1000 + i*8, size); word(0x1004 + i*8, ea);
}
#define PLAN(n, dest) spu_dma_plan_get_run(ls, sizeof ls, 0x1000, (n), (dest), &r)
int main(void)
{
    spu_dma_list_run r;
    entry(0, 16, 0x10100); entry(1, 32, 0x10110); entry(2, 64, 0x10130);
    assert(PLAN(3, 0x2000) == 3 && r.bytes == 112 && r.ea == 0x10100 && r.lsa == 0x2000);
    assert(r.sizes[0] == 16 && r.sizes[1] == 32 && r.sizes[2] == 64);
    /* An invalid/stalled later element must be handled by the scalar path. */
    const uint32_t invalid[] = {0, 1, 17, 0x4001, 0x80000040u, 0x10040u};
    for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        entry(2, invalid[i], 0x10130);
        assert(PLAN(3, 0x2000) == 2 && r.bytes == 48);
    }
    entry(2, 64, 0x10140); assert(PLAN(3, 0x2000) == 2);
    entry(1, 32, 0x10111); assert(!PLAN(3, 0x2000));
    entry(1, 32, 0x10110); entry(2, 64, 0x10130);
    assert(!PLAN(3, 0x1000)); assert(!PLAN(3, 0xff0));
    assert(PLAN(3, 0xfd0) == 2 && r.bytes == 48); /* stops before list overlap */
    assert(!PLAN(3, 0x3fff0)); assert(!PLAN(3, 0x2001));
    assert(!spu_dma_plan_get_run(ls, sizeof ls, 0x3fff8, 2, 0x2000, &r));
    assert(!spu_dma_plan_get_run(ls, sizeof ls, 0x1001, 2, 0x2000, &r));
    entry(0, 16, 0x1fff0); entry(1, 16, 0x20000);
    assert(!PLAN(2, 0x2000)); /* don't combine across commitment-cache regions */
    entry(0, 16, 0x0ffff0); entry(1, 16, 0x100000);
    assert(!PLAN(2, 0x2000));
    entry(0, 0x2000, 0x20000); entry(1, 0x2000, 0x22000); entry(2, 16, 0x24000);
    assert(PLAN(3, 0x8000) == 2 && r.bytes == 0x4000);
    for (unsigned i = 0; i < 40; ++i) entry(i, 16, 0x30000 + i*16);
    assert(PLAN(40, 0x2000) == SPU_DMA_LIST_RUN_MAX && r.bytes == 512);
    puts("DMA list planner: bounds, contiguity, stalls and list overlap PASS");
    return 0;
}
