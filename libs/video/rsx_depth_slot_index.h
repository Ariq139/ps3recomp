#ifndef PS3RECOMP_RSX_DEPTH_SLOT_INDEX_H
#define PS3RECOMP_RSX_DEPTH_SLOT_INDEX_H
#include <stdint.h>
#include <string.h>
/* Each bucket retains all candidate slots, not one arbitrary alias. The
 * caller compares exact EA/layout and live write serials. Ascending slot
 * order preserves first-slot tie breaking. */
typedef struct { uint32_t bucket[64]; } rsx_depth_slot_index;
static inline unsigned rsx_depth_slot_bucket(uint32_t ea)
{
    return ((ea^(ea>>8)^(ea>>16))*UINT32_C(2654435761))>>26;
}
static inline void rsx_depth_slot_index_clear(rsx_depth_slot_index* index)
{
    memset(index,0,sizeof(*index));
}
static inline void rsx_depth_slot_index_add(rsx_depth_slot_index* index,uint32_t ea,unsigned slot)
{
    if(slot<32u)index->bucket[rsx_depth_slot_bucket(ea)]|=UINT32_C(1)<<slot;
}
static inline uint32_t rsx_depth_slot_candidates(const rsx_depth_slot_index* index,uint32_t ea)
{
    return index->bucket[rsx_depth_slot_bucket(ea)];
}
static inline unsigned rsx_depth_slot_next(uint32_t* mask)
{
    unsigned i=0;
    uint32_t bits=*mask;
    if(!bits)return 32;
    while(!(bits&1u)){++i;bits>>=1;}
    *mask&=*mask-1u;
    return i;
}
#endif
