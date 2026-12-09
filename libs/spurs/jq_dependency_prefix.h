/* Include after JqTask and JqCompletionWaiter. Caller holds the pool lock
 * and checks the waiter's generation. Only QUEUED nodes in this queue's
 * existing dispatch list are considered, not executing tasks or future
 * admissions. A prefix preference is a host scheduling heuristic; it is
 * not a new guest dependency edge. Never bypass the head itself. */
#ifndef PS3RECOMP_JQ_DEPENDENCY_PREFIX_H
#define PS3RECOMP_JQ_DEPENDENCY_PREFIX_H
#define JQ_DEPENDENCY_PREFIX_LIMIT 32u
static inline int jq_prefix_matches_waiter(const JqTask* head,
                                           const JqCompletionWaiter* w,
                                           unsigned limit)
{
    for(const JqTask* t=head;t&&limit;--limit,t=t->next){
        if(w->id ? t->id==w->id :
           ((w->mask&(1u<<t->tag))&&t->tag_serial<=w->target[t->tag]))
            return 1;
    }
    return 0;
}
#endif
