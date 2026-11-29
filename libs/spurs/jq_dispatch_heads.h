#ifndef PS3RECOMP_JQ_DISPATCH_HEADS_H
#define PS3RECOMP_JQ_DISPATCH_HEADS_H

/* Include after JqTask and jq_task_runnable are defined. The pool lock
 * protects these lists. A blocked head implies every later job on that
 * queue is blocked by the same earlier pending job or barrier. */
typedef struct {
    JqTask* head[CELL_SPURS_JQ_MAX_QUEUES];
    JqTask* tail[CELL_SPURS_JQ_MAX_QUEUES];
    uint32_t active;
} JqDispatchHeads;

static inline void jq_heads_enqueue(JqDispatchHeads* h, JqTask* t)
{
    const unsigned q = t->queue_slot;
    t->next = NULL;
    if (h->tail[q]) h->tail[q]->next = t;
    else h->head[q] = t;
    h->tail[q] = t;
    h->active |= 1u << q;
}

static inline JqTask* jq_heads_take(JqDispatchHeads* h)
{
    JqTask* best = NULL;
    uint32_t mask = h->active;
    for (unsigned q = 0; mask; ++q, mask >>= 1) {
        if (!(mask & 1u)) continue;
        JqTask* t = h->head[q];
        if ((!best || t->sequence < best->sequence) && jq_task_runnable(t)) best = t;
    }
    if (best) {
        const unsigned q = best->queue_slot;
        h->head[q] = best->next;
        if (!h->head[q]) {
            h->tail[q] = NULL;
            h->active &= ~(1u << q);
        }
        best->next = NULL;
    }
    return best;
}
#endif
