#ifndef PS3RECOMP_SPU_COH_HOLDER_INDEX_H
#define PS3RECOMP_SPU_COH_HOLDER_INDEX_H
/* All operations occur under the existing lock-line lock. This indexes
 * registry membership, not reservation addresses: notification and lock-free
 * retargeting are deliberately untouched. Zero means no trusted slot. */
static inline unsigned spu_coh_holder_find(spu_context** holders, unsigned n,
    spu_context* ctx, int indexed)
{
    if (indexed) {
        unsigned slot = ctx->coh_holder_slot;
        if (slot && slot <= n && holders[slot-1] == ctx) return slot-1;
    }
    for (unsigned i = 0; i < n; ++i) {
        if (holders[i] == ctx) {
            if (indexed) ctx->coh_holder_slot = i+1;
            return i;
        }
    }
    return n;
}
static inline void spu_coh_holder_insert(spu_context** holders, unsigned* n,
    spu_context* ctx, int indexed)
{
    holders[*n] = ctx;
    ++*n;
    if (indexed) ctx->coh_holder_slot = *n;
}
static inline void spu_coh_holder_remove(spu_context** holders, unsigned* n,
    unsigned i, int indexed)
{
    --*n;
    if (i != *n) {
        holders[i] = holders[*n];
        if (indexed) holders[i]->coh_holder_slot = i+1;
    }
    /* Do not touch the removed object here: forget_range may be cleaning
     * a thread's stack. Ordinary unregister clears its own slot. */
}
#endif
