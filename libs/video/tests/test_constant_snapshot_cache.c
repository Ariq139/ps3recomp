#include "rsx_constant_snapshot_cache.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
/* Exercise unchanged snapshots, sparse bank/tail updates, reset and immutable
 * earlier draws against the exact old contiguous path. */
static void test_split_equivalence(void)
{
    enum { slots = 64, batches = 64 };
    unsigned char bank[RSX_CONSTANT_BANK_BYTES] = {0};
    unsigned char tail[RSX_CONSTANT_SNAPSHOT_BYTES - RSX_CONSTANT_BANK_BYTES] = {0};
    unsigned char snapshot[RSX_CONSTANT_SNAPSHOT_BYTES];
    unsigned char scratch[RSX_CONSTANT_SNAPSHOT_BYTES];
    const size_t bytes = slots * sizeof(snapshot);
    unsigned char* legacy = malloc(bytes);
    unsigned char* split = malloc(bytes);
    assert(legacy && split);
    uint32_t seed = 0x374bd12u;
    for (unsigned batch = 0; batch < batches; ++batch) {
        rsx_constant_snapshot_cache a = {0}, b = {0};
        memset(legacy, 0xA5, bytes);
        memset(split, 0xA5, bytes);
        for (unsigned slot = 0; slot < slots; ++slot) {
            seed = seed * 1664525u + 1013904223u;
            if (slot % 5 == 1) bank[(seed >> 8) % sizeof(bank)] ^= 0x9Bu;
            if (slot % 7 == 2) tail[(seed >> 8) % sizeof(tail)] ^= 0x55u;
            memcpy(snapshot, bank, sizeof(bank));
            memcpy(snapshot + sizeof(bank), tail, sizeof(tail));
            uint32_t sa = rsx_constant_snapshot_record(&a, snapshot, slot, legacy);
            memcpy(scratch + sizeof(bank), tail, sizeof(tail));
            const void* source = bank;
            if (slot % 11 == 3) {
                memcpy(scratch, bank, sizeof(bank));
                source = scratch;
            }
            uint32_t sb = rsx_constant_snapshot_record_split(&b, source, scratch, slot, split);
            assert(sa == sb && sa <= slot);
            assert(!memcmp(legacy, split, bytes));
            assert(!memcmp(split + sb * sizeof(snapshot), snapshot, sizeof(snapshot)));
        }
    }
    free(split);
    free(legacy);
}


int main(void) {
 rsx_constant_snapshot_cache c={0};unsigned char data[RSX_CONSTANT_SNAPSHOT_BYTES]={0};
 unsigned char* gpu=malloc(4*RSX_CONSTANT_SNAPSHOT_BYTES);assert(gpu);memset(gpu,0xA5,4*RSX_CONSTANT_SNAPSHOT_BYTES);
 assert(rsx_constant_snapshot_record(&c,data,0,gpu)==0);
 assert(rsx_constant_snapshot_record(&c,data,1,gpu)==0);
 for(unsigned i=0;i<RSX_CONSTANT_SNAPSHOT_BYTES;++i)assert(gpu[RSX_CONSTANT_SNAPSHOT_BYTES+i]==0xA5);
 data[8192]=1;assert(rsx_constant_snapshot_record(&c,data,2,gpu)==2);
 assert(gpu[8192]==0 && gpu[2*RSX_CONSTANT_SNAPSHOT_BYTES+8192]==1);
 data[8224]=2;assert(rsx_constant_snapshot_record(&c,data,3,gpu)==3);
 c.valid=0;assert(rsx_constant_snapshot_record(&c,data,0,gpu)==0);
 assert(!memcmp(gpu,data,sizeof(data)));
 /* Compare exact split snapshots to the old contiguous recording path. */
 unsigned char *gpu2=malloc(4*RSX_CONSTANT_SNAPSHOT_BYTES);assert(gpu2);
 memset(gpu,0xA5,4*RSX_CONSTANT_SNAPSHOT_BYTES);
 memset(gpu2,0xA5,4*RSX_CONSTANT_SNAPSHOT_BYTES);
 rsx_constant_snapshot_cache a={0},b={0};
 for(unsigned i=0;i<4;++i){
   if(i==2)data[0]^=0xFF;
   if(i==3)data[8224]^=0x01;
   assert(rsx_constant_snapshot_record(&a,data,i,gpu)==
     rsx_constant_snapshot_record_parts(&b,data,data+RSX_CONSTANT_BANK_BYTES,i,gpu2));
   assert(!memcmp(gpu,gpu2,4*RSX_CONSTANT_SNAPSHOT_BYTES));
 }
 free(gpu2);free(gpu);
 test_split_equivalence();
 puts("constant snapshots: reuse, no redundant upload, immutable previous draws, viewport, branch bits and batch reset passed");
}
