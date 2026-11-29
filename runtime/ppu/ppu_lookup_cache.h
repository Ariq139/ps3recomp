#ifndef PS3RECOMP_PPU_LOOKUP_CACHE_H
#define PS3RECOMP_PPU_LOOKUP_CACHE_H
#include <stddef.h>
#include <stdint.h>

/* Same total entry count as the existing direct-mapped tables. Two ways,
 * generation-qualified keys and LRU replacement inside each set. */
template<class Value, size_t Sets>
struct PpuLookupCache {
    static_assert(Sets && !(Sets & (Sets-1)), "power of two sets required");
    struct Slot { uintptr_t key; uint32_t gen; bool valid; Value value; };
    Slot entries[Sets][2];
    unsigned char next[Sets];
    static size_t bucket(uintptr_t key) {
        uintptr_t x=key>>2;
        x^=x>>11;x^=x>>21;
        return (size_t)x & (Sets-1);
    }
    bool get(uintptr_t key, uint32_t gen, Value& value) {
        size_t b=bucket(key);
        for (unsigned w=0;w<2;++w) {
            const Slot& s=entries[b][w];
            if(s.valid && s.key==key && s.gen==gen) {
                value=s.value;next[b]=(unsigned char)(w^1u);return true;
            }
        }
        return false;
    }
    void put(uintptr_t key, uint32_t gen, Value value) {
        size_t b=bucket(key);unsigned w=next[b];
        for(unsigned i=0;i<2;++i) {
            if(entries[b][i].valid && entries[b][i].key==key) {w=i;break;}
            if(!entries[b][i].valid || entries[b][i].gen!=gen) w=i;
        }
        entries[b][w]=Slot{key,gen,true,value};
        next[b]=(unsigned char)(w^1u);
    }
};
#endif
