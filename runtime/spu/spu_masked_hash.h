#ifndef PS3RECOMP_SPU_MASKED_HASH_H
#define PS3RECOMP_SPU_MASKED_HASH_H
#include <stdint.h>
#include <stddef.h>
#define SPU_MASKED_HASH_SLOTS 8u
#define SPU_MASKED_HASH_PRIME UINT64_C(1099511628211)
#define SPU_MASKED_HASH_SEED UINT64_C(1469598103934665603)
/* For FNV-1a, each zero byte multiplies by the prime. Unsigned
 * multiplication is modulo 2^64, so exponentiation is exact. */
static inline uint64_t spu_masked_hash(const uint8_t* bytes, size_t n,
                                      size_t off, size_t len)
{
    uint64_t h=SPU_MASKED_HASH_SEED;
    if (off>n || len>n-off) {
        for (size_t i=0;i<n;++i)
            h=(h ^ ((i-off<len)?0:bytes[i]))*SPU_MASKED_HASH_PRIME;
        return h;
    }
    for (size_t i=0;i<off;++i) h=(h^bytes[i])*SPU_MASKED_HASH_PRIME;
    uint64_t factor=SPU_MASKED_HASH_PRIME;
    size_t remaining=len;
    while (remaining) {
        if (remaining&1u) h*=factor;
        remaining>>=1;
        factor*=factor;
    }
    for (size_t i=off+len;i<n;++i) h=(h^bytes[i])*SPU_MASKED_HASH_PRIME;
    return h;
}
/* Cache only within a single lookup of one immutable input. Different
 * mask geometry cannot alias, and registration order is preserved. */
typedef struct {
    size_t off,len;
    uint64_t hash;
    int valid;
} spu_masked_hash_entry;
typedef struct {
    spu_masked_hash_entry entries[SPU_MASKED_HASH_SLOTS];
    unsigned next;
} spu_masked_hash_cache;
static inline uint64_t spu_masked_hash_get(spu_masked_hash_cache* cache,
    const uint8_t* bytes,size_t n,size_t off,size_t len)
{
    for(unsigned i=0;i<SPU_MASKED_HASH_SLOTS;++i) {
        const spu_masked_hash_entry* e=&cache->entries[i];
        if(e->valid && e->off==off && e->len==len) return e->hash;
    }
    const uint64_t h=spu_masked_hash(bytes,n,off,len);
    spu_masked_hash_entry* e=&cache->entries[cache->next++ % SPU_MASKED_HASH_SLOTS];
    e->off=off;e->len=len;e->hash=h;e->valid=1;
    return h;
}
#endif
