#include "../rsx_depth_slot_index.h"
#include "../rsx_d3d12_depth_layout.h"
#include <stdio.h>
#include <stdlib.h>
static void check(int ok){if(!ok)abort();}
typedef struct {rsx_depth_key key;uint64_t serial;int live;} Slot;
static int lookup(const Slot* slots,uint32_t mask,rsx_depth_key key,int strict)
{
    int best=-1;uint64_t serial=0;
    for(unsigned i=rsx_depth_slot_next(&mask);i<32;i=rsx_depth_slot_next(&mask)) {
        if(!slots[i].live || slots[i].key.ea!=key.ea)continue;
        if(strict){if(rsx_depth_key_equal(slots[i].key,key,1))return (int)i;}
        else if(rsx_depth_newer(best,serial,slots[i].serial)){best=(int)i;serial=slots[i].serial;}
    }
    return best;
}
int main(void)
{
    uint32_t rng=1;
    for(unsigned trial=0;trial<4096;++trial) {
        Slot slots[32];rsx_depth_slot_index index;rsx_depth_slot_index_clear(&index);
        for(unsigned i=0;i<32;++i){
            rng=rng*1664525u+1013904223u;slots[i].key.ea=0x10000u+((rng>>16)&15u)*256u;
            slots[i].key.pitch=((rng>>12)&7u)*128u;
            slots[i].key.format=1u+((rng>>11)&1u);
            slots[i].serial=(rng>>8)&31u;slots[i].live=(rng>>31)!=0;
            if(slots[i].live)rsx_depth_slot_index_add(&index,slots[i].key.ea,i);
        }
        for(unsigned i=0;i<32;++i)for(int strict=0;strict<=1;++strict){
            rsx_depth_key key=slots[i].key;
            check(lookup(slots,rsx_depth_slot_candidates(&index,key.ea),key,strict)
                ==lookup(slots,UINT32_MAX,key,strict));
            key.ea+=0x100000u;
            check(lookup(slots,rsx_depth_slot_candidates(&index,key.ea),key,strict)
                ==lookup(slots,UINT32_MAX,key,strict));
        }
    }
    puts("PASS: indexed depth aliases and exact layouts match full ordered scans");
    return 0;
}
