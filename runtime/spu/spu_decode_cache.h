#ifndef PS3RECOMP_SPU_DECODE_CACHE_H
#define PS3RECOMP_SPU_DECODE_CACHE_H
/* Included after spu_ins and spu_decode1. Always fetch the live word first.
 * The decoder is a pure function of the exact PC and instruction word. */
#define SPU_DECODE_CACHE_SIZE 512u
typedef struct {
    uint32_t pc, word;
    int valid;
    spu_ins decoded;
} spu_decode_cache_entry;
static inline void spu_decode_cached(spu_decode_cache_entry* cache,
    uint32_t word, uint32_t pc, spu_ins* out)
{
    if (!cache) { spu_decode1(word, pc, out); return; }
    spu_decode_cache_entry* e = &cache[(pc >> 2) & (SPU_DECODE_CACHE_SIZE - 1u)];
    if (!e->valid || e->pc != pc || e->word != word) {
        spu_decode1(word, pc, &e->decoded);
        e->pc = pc; e->word = word; e->valid = 1;
    }
    *out = e->decoded;
}
#endif
