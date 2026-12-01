#ifndef PS3RECOMP_SYS_MEMORY_ACTIVE_INDEX_H
#define PS3RECOMP_SYS_MEMORY_ACTIVE_INDEX_H
#include <stdint.h>
/* Included after sys_memory.h. The authoritative array remains slot ordered. */
typedef struct { uint64_t words[(SYS_MEMORY_ALLOC_MAX+63u)/64u]; } sys_mem_active_index;
static inline unsigned sys_mem_low_bit(uint64_t bits)
{
#if defined(__GNUC__) || defined(__clang__)
    return (unsigned)__builtin_ctzll(bits);
#else
    unsigned n=0; while (!(bits&1u)) { bits>>=1; ++n; } return n;
#endif
}
static inline void sys_mem_index_set(sys_mem_active_index* x,unsigned slot,int active)
{
    const uint64_t mask=1ull<<(slot%64u);
    if (active) x->words[slot/64u]|=mask;
    else x->words[slot/64u]&=~mask;
}
static inline int sys_mem_index_next(const sys_mem_active_index* x,unsigned start,int active)
{
    if (start>=SYS_MEMORY_ALLOC_MAX) return SYS_MEMORY_ALLOC_MAX;
    unsigned w=start/64u;
    uint64_t bits=(active?x->words[w]:~x->words[w]) & (~0ull<<(start%64u));
    for (;;) {
        if (bits) {
            unsigned i=w*64u+sys_mem_low_bit(bits);
            return i<SYS_MEMORY_ALLOC_MAX?(int)i:SYS_MEMORY_ALLOC_MAX;
        }
        if (++w>=(SYS_MEMORY_ALLOC_MAX+63u)/64u) return SYS_MEMORY_ALLOC_MAX;
        bits=active?x->words[w]:~x->words[w];
    }
}
#endif
