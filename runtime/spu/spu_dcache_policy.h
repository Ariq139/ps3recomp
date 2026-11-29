#ifndef PS3RECOMP_SPU_DCACHE_POLICY_H
#define PS3RECOMP_SPU_DCACHE_POLICY_H
/* Included after spu_context and spu_lifted_fn. Keep the original positive
 * cache key and only admit misses that cannot invoke overlay verification. */
#define SPU_DCACHE_NEGATIVE 4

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
static inline void spu_dcache_store(spu_dcache_ent* e, const spu_context* c,
    uint32_t id, uint32_t lsa, uint32_t rgen, spu_lifted_fn fn, int reloc, int mode)
{
    if (!fn && !spu_dcache_negative_allowed(c, mode)) return;
    e->fn = fn; e->id = id; e->lsa = lsa; e->rgen = rgen;
    e->residency = c->dcache_residency; e->image = c->image_id;
    e->ovl = c->resident_ovl; e->task = c->resident_task;
    e->reloc = fn ? reloc : 0; e->reloc_delta = c->reloc_delta;
}
static inline void spu_dcache_invalidate(spu_dcache_ent* e)
{
    e->id = 0; e->fn = NULL;
}
#endif
