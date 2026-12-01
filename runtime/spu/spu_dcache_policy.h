#ifndef PS3RECOMP_SPU_DCACHE_POLICY_H
#define PS3RECOMP_SPU_DCACHE_POLICY_H
/* Included after spu_context and spu_lifted_fn. Keep the original positive
 * cache key and only admit misses that cannot invoke overlay verification. */
#define SPU_DCACHE_NEGATIVE 4
#define SPU_DCACHE_ASSOC 8
#define SPU_DCACHE_ENTRIES 512u
#define SPU_DCACHE_SETS (SPU_DCACHE_ENTRIES / 2u)

typedef struct {
    spu_lifted_fn fn;
    uint32_t id, lsa, rgen, residency;
    int image, ovl, task;
    int reloc;
    int32_t reloc_delta;
} spu_dcache_ent;

static inline int spu_dcache_negative_allowed(const spu_context* c, int mode)
{
    if (!(mode & SPU_DCACHE_NEGATIVE)) return 0;
    for (unsigned i = 0; i < 4; ++i)
        if (c->resident_code[i].image_id) return 0;
    return 1;
}
static inline int spu_dcache_matches(const spu_dcache_ent* e,
    const spu_context* c, uint32_t id, uint32_t lsa, uint32_t rgen, int mode)
{
    return id && e->id == id && e->lsa == lsa && e->rgen == rgen &&
        e->residency == c->dcache_residency && e->image == c->image_id &&
        e->ovl == c->resident_ovl && e->task == c->resident_task &&
        (e->fn || spu_dcache_negative_allowed(c, mode));
}
static inline int spu_dcache_store(spu_dcache_ent* e, const spu_context* c,
    uint32_t id, uint32_t lsa, uint32_t rgen, spu_lifted_fn fn, int reloc, int mode)
{
    if (!fn && !spu_dcache_negative_allowed(c, mode)) return 0;
    e->fn = fn; e->id = id; e->lsa = lsa; e->rgen = rgen;
    e->residency = c->dcache_residency; e->image = c->image_id;
    e->ovl = c->resident_ovl; e->task = c->resident_task;
    e->reloc = fn ? reloc : 0; e->reloc_delta = c->reloc_delta;
    return 1;
}
static inline void spu_dcache_invalidate(spu_dcache_ent* e)
{
    e->id = 0; e->fn = NULL;
}

/* Same 512-entry budget. Fold upper PC bits that previously aliased every
 * 2 KiB. The original direct mapping is retained when the switch is off. */
static inline unsigned spu_dcache_set(uint32_t id, uint32_t lsa)
{
    const uint32_t word = lsa >> 2;
    return (word ^ (word >> 8) ^ (word >> 16) ^ (id * 0x9E3779B1u)) &
        (SPU_DCACHE_SETS - 1u);
}

/* Return either an exact hit or a candidate for a later admitted store.
 * A declined negative store must not modify replacement metadata. */
static inline spu_dcache_ent* spu_dcache_probe(spu_dcache_ent* entries,
    uint8_t* next, const spu_context* c, uint32_t id, uint32_t lsa,
    uint32_t rgen, int mode, int* hit)
{
    if (!(mode & SPU_DCACHE_ASSOC)) {
        spu_dcache_ent* e = &entries[((lsa >> 2) ^ (id * 0x9E3779B1u)) &
            (SPU_DCACHE_ENTRIES - 1u)];
        *hit = spu_dcache_matches(e, c, id, lsa, rgen, mode);
        return e;
    }
    const unsigned set = spu_dcache_set(id, lsa);
    spu_dcache_ent* ways = entries + set * 2u;
    const unsigned lru = next[set], mru = lru ^ 1u;
    if (spu_dcache_matches(&ways[mru], c, id, lsa, rgen, mode)) {
        *hit = 1;
        return &ways[mru];
    }
    if (spu_dcache_matches(&ways[lru], c, id, lsa, rgen, mode)) {
        next[set] = (uint8_t)mru;
        *hit = 1;
        return &ways[lru];
    }
    *hit = 0;
    /* A different context id may still be live; only a zero id or old
     * registry generation establishes that an entry is obsolete. */
    if (!ways[lru].id || ways[lru].rgen != rgen) return &ways[lru];
    if (!ways[mru].id || ways[mru].rgen != rgen) return &ways[mru];
    return &ways[lru];
}

static inline void spu_dcache_note_store(spu_dcache_ent* entries, uint8_t* next,
    const spu_dcache_ent* stored, int mode)
{
    if (mode & SPU_DCACHE_ASSOC) {
        const unsigned slot = (unsigned)(stored - entries);
        next[slot / 2u] = (uint8_t)((slot & 1u) ^ 1u);
    }
}
#endif
