#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t addr; int image_id; void* fn; } spu_reg_entry;
#include "../runtime/spu/spu_registry_image_index.h"
#define N 2048u
static spu_reg_entry entries[N];
static uint32_t slots[2*N];
static uint32_t rng=0x56123478u;
static uint32_t next(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng;
}
static uint32_t oracle(uint32_t count, uint32_t addr, int image, int dispatch)
{
    for (uint32_t i=0;i<count;++i)
        if (entries[i].addr==addr && (entries[i].image_id==image ||
                (dispatch && entries[i].image_id==0))) return i+1u;
    return 0;
}
static void put(uint32_t i,uint32_t addr,int image)
{
    entries[i].addr=addr; entries[i].image_id=image;
    assert(spu_registry_pair_insert(slots,2*N-1,entries,i));
}
int main(void)
{
    put(0,0x100,0); put(1,0x100,0x5009); put(2,0x200,0x5009);
    put(3,0x200,0); put(4,0x200,0x5009); put(5,0x300,-9);
    assert(spu_registry_pair_dispatch(slots,2*N-1,entries,6,0x100,0x5009)==1);
    assert(spu_registry_pair_dispatch(slots,2*N-1,entries,6,0x200,0x5009)==3);
    assert(spu_registry_pair_find(slots,2*N-1,entries,6,0x200,0x5009)==3);
    assert(!spu_registry_pair_find(slots,2*N-1,entries,2,0x200,0x5009));
    assert(spu_registry_pair_dispatch(slots,2*N-1,entries,6,0x300,-9)==6);
    const int images[]={0,1,2,0x5009,0x500a,-9,0x12345678};
    for(uint32_t i=6;i<N;++i) put(i,(next()%128u)*4u,images[next()%7u]);
    for(uint32_t i=0;i<50000u;++i) {
        uint32_t count=next()%(N+1u), addr=(next()%160u)*4u;
        int image=images[1+next()%6u];
        assert(spu_registry_pair_find(slots,2*N-1,entries,count,addr,image)==oracle(count,addr,image,0));
        assert(spu_registry_pair_dispatch(slots,2*N-1,entries,count,addr,image)==oracle(count,addr,image,1));
    }
    puts("SPU image index: wildcard order, full image IDs, duplicates and publication bounds PASS");
    return 0;
}
