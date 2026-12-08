#ifndef PS3RECOMP_JQ_DISPATCH_HEADS_H
#define PS3RECOMP_JQ_DISPATCH_HEADS_H

/* Include after JqTask and jq_task_runnable are defined. The pool lock
 * protects these lists. A blocked head implies every later job on that
 * queue is blocked by the same earlier pending job or barrier. */
typedef struct {
    JqTask* head[CELL_SPURS_JQ_MAX_QUEUES];
    JqTask* tail[CELL_SPURS_JQ_MAX_QUEUES];
    uint32_t active;
    uint32_t ready; /* optional ready-head index, refreshed under pool lock */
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

static inline void jq_heads_refresh(JqDispatchHeads* h,unsigned q)
{
    if(h->head[q] && jq_task_runnable(h->head[q]))h->ready|=1u<<q;
    else h->ready&=~(1u<<q);
}

/* Restrict selection to a subset without changing the authoritative ready
 * mask or the original per-queue barrier predicates. */
static inline JqTask* jq_heads_take_ready_mask(JqDispatchHeads* h,uint32_t allowed)
{
    JqTask* best=NULL;
    uint32_t mask=h->ready&allowed;
    while(mask) {
        unsigned q=0;
        uint32_t bits=mask;
        while(!(bits&1u)){++q;bits>>=1;}
        mask&=mask-1u;
        JqTask* t=h->head[q];
        if(t && jq_task_runnable(t)) {
            if(!best || t->sequence<best->sequence)best=t;
        } else jq_heads_refresh(h,q);
    }
    if(best) {
        const unsigned q=best->queue_slot;
        h->head[q]=best->next;
        if(!h->head[q]){h->tail[q]=NULL;h->active&=~(1u<<q);}
        best->next=NULL;
        jq_heads_refresh(h,q);
    }
    return best;
}

static inline JqTask* jq_heads_take_ready(JqDispatchHeads* h)
{
    return jq_heads_take_ready_mask(h,UINT32_MAX);
}

/* A preference may bypass the oldest runnable head once. Only a successful
 * oldest dispatch restores the credit; empty/blocked polls do not. Caller
 * holds the pool lock, and preferred is derived from live waiters. */
static inline JqTask* jq_heads_take_preferred(JqDispatchHeads* h,
    uint32_t preferred,unsigned* prefer_next)
{
    JqTask* t=NULL;
    if(*prefer_next && preferred) {
        t=jq_heads_take_ready_mask(h,preferred);
        if(t) { *prefer_next=0; return t; }
    }
    t=jq_heads_take_ready(h);
    if(t) *prefer_next=1;
    return t;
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
