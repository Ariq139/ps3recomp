#ifndef PS3RECOMP_SPU_COH_LINE_INDEX_H
#define PS3RECOMP_SPU_COH_LINE_INDEX_H
#include <stdint.h>
#include <string.h>

/* All mutations and walks hold the existing lock-line lock. Links are
 * registry slot + 1, not pointers into the reallocatable node array. */
#define SPU_COH_LINE_BUCKETS 1024u
typedef struct { unsigned prev, next, bucket; } spu_coh_line_node;
static inline unsigned spu_coh_line_bucket(uint32_t ea)
{
    uint32_t x = ea >> 7;
    x ^= x >> 10; x ^= x >> 20;
    return x & (SPU_COH_LINE_BUCKETS - 1u);
}
static inline void spu_coh_line_unlink(unsigned* heads, spu_coh_line_node* nodes, unsigned slot)
{
    spu_coh_line_node* n = &nodes[slot];
    if (!n->bucket) return;
    if (n->prev) nodes[n->prev-1].next = n->next;
    else heads[n->bucket-1] = n->next;
    if (n->next) nodes[n->next-1].prev = n->prev;
    memset(n, 0, sizeof(*n));
}
static inline void spu_coh_line_link(unsigned* heads, spu_coh_line_node* nodes, unsigned slot, unsigned bucket)
{
    spu_coh_line_node* n = &nodes[slot];
    if (n->bucket == bucket+1) return;
    spu_coh_line_unlink(heads, nodes, slot);
    n->bucket = bucket+1; n->next = heads[bucket];
    if (n->next) nodes[n->next-1].prev = slot+1;
    heads[bucket] = slot+1;
}
static inline void spu_coh_line_remove(unsigned* heads, spu_coh_line_node* nodes, unsigned slot, unsigned last)
{
    spu_coh_line_unlink(heads, nodes, slot);
    if (slot == last) return;
    const unsigned bucket = nodes[last].bucket;
    spu_coh_line_unlink(heads, nodes, last);
    if (bucket) spu_coh_line_link(heads, nodes, slot, bucket-1);
}
#endif
