#ifndef PS3RECOMP_SPU_COH_WATCH_INDEX_H
#define PS3RECOMP_SPU_COH_WATCH_INDEX_H
#include <stdint.h>
/* Include after the caller-owned spu_coh_watch definition. All operations
 * use the existing lock-line lock. One list per bucket preserves reverse
 * registration order of same-line callbacks, including hash collisions. */
#define SPU_COH_WATCH_BUCKETS 256u
static inline unsigned spu_coh_watch_bucket(uint32_t line, int indexed)
{
    if (!indexed) return 0;
    uint32_t h = line >> 7;
    h ^= h >> 8;
    h *= 0x7feb352du;
    return (h ^ (h >> 15)) & (SPU_COH_WATCH_BUCKETS - 1u);
}
static inline void spu_coh_watch_link(spu_coh_watch** heads, spu_coh_watch* w, int indexed)
{
    spu_coh_watch** head = &heads[spu_coh_watch_bucket(w->line, indexed)];
    w->next = *head;
    *head = w;
}
/* Return actual membership removal, so the caller can update its count
 * without traversing the same bucket twice under the coherence lock. */
static inline int spu_coh_watch_unlink(spu_coh_watch** heads, spu_coh_watch* w, int indexed)
{
    for (spu_coh_watch** link = &heads[spu_coh_watch_bucket(w->line, indexed)];
         *link; link = &(*link)->next) {
        if (*link != w) continue;
        *link = w->next;
        w->next = 0;
        return 1;
    }
    return 0;
}
static inline void spu_coh_watch_notify(spu_coh_watch** heads, uint32_t line, int indexed)
{
    for (spu_coh_watch* w = heads[spu_coh_watch_bucket(line, indexed)]; w; w = w->next)
        if (w->line == line) w->wake(w->opaque);
}
#endif
