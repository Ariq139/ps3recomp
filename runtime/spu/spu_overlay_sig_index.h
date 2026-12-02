#ifndef PS3RECOMP_SPU_OVERLAY_SIG_INDEX_H
#define PS3RECOMP_SPU_OVERLAY_SIG_INDEX_H

#include <stdint.h>
#include <string.h>

/* Single registration writer. Slots are immutable after release publication.
 * The caller snapshots the source count before probing; indices beyond that
 * count are ignored. Duplicate signatures keep the first registration. */
#define SPU_OVL_SIG_INDEX_SIZE 512u
typedef struct {
    uint8_t sig[16];
    unsigned entry_plus_one;
} spu_ovl_sig_slot;
typedef struct { spu_ovl_sig_slot slots[SPU_OVL_SIG_INDEX_SIZE]; } spu_ovl_sig_index;

static inline unsigned spu_ovl_sig_hash(const uint8_t sig[16])
{
    uint32_t a, b, c, d;
    memcpy(&a, sig, 4); memcpy(&b, sig+4, 4);
    memcpy(&c, sig+8, 4); memcpy(&d, sig+12, 4);
    uint32_t h = a * 0x9e3779b1u ^ b * 0x85ebca6bu ^ c * 0xc2b2ae35u ^ d * 0x27d4eb2fu;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15;
    return h & (SPU_OVL_SIG_INDEX_SIZE - 1u);
}

/* Returns 0 only if the index is full. Production admits at most 128 entries. */
static inline int spu_ovl_sig_insert(spu_ovl_sig_index* index, const uint8_t sig[16], unsigned entry)
{
    unsigned p = spu_ovl_sig_hash(sig);
    for (unsigned n = 0; n < SPU_OVL_SIG_INDEX_SIZE; ++n, p = (p+1u) & (SPU_OVL_SIG_INDEX_SIZE-1u)) {
        spu_ovl_sig_slot* s = &index->slots[p];
        if (__atomic_load_n(&s->entry_plus_one, __ATOMIC_ACQUIRE)) {
            if (!memcmp(s->sig, sig, 16)) return 1;
            continue;
        }
        memcpy(s->sig, sig, 16);
        __atomic_store_n(&s->entry_plus_one, entry+1u, __ATOMIC_RELEASE);
        return 1;
    }
    return 0;
}

static inline int spu_ovl_sig_find(const spu_ovl_sig_index* index, const uint8_t sig[16], unsigned count)
{
    unsigned p = spu_ovl_sig_hash(sig);
    for (unsigned n = 0; n < SPU_OVL_SIG_INDEX_SIZE; ++n, p = (p+1u) & (SPU_OVL_SIG_INDEX_SIZE-1u)) {
        const spu_ovl_sig_slot* s = &index->slots[p];
        const unsigned entry = __atomic_load_n(&s->entry_plus_one, __ATOMIC_ACQUIRE);
        if (!entry) return -1;
        if (entry <= count && !memcmp(s->sig, sig, 16)) return (int)(entry-1u);
    }
    return -1;
}
#endif
