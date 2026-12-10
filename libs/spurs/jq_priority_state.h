#ifndef PS3RECOMP_JQ_PRIORITY_STATE_H
#define PS3RECOMP_JQ_PRIORITY_STATE_H
/* Include after Windows types/API declarations. All calls are serialized
 * by the JQ pool lock, with the worker and its handle still alive. */
typedef struct { int base, known, boosted, disabled; } JqPriorityState;
static inline void jq_priority_begin(JqPriorityState* p,HANDLE thread,int lazy)
{
    p->known=!lazy;
    p->boosted=0;
    if(p->known)p->base=GetThreadPriority(thread);
}
/* No base query is needed until a real target asks for donation. Once
 * captured, the base belongs to this job, including multiple boost cycles. */
static inline int jq_priority_apply(JqPriorityState* p,HANDLE thread,int desired)
{
    if(p->disabled||desired==p->boosted)return 1;
    if(!p->known){
        if(!desired)return 1;
        p->base=GetThreadPriority(thread);
        p->known=1;
    }
    if(p->base==THREAD_PRIORITY_ERROR_RETURN||p->base>=THREAD_PRIORITY_ABOVE_NORMAL)return 1;
    if(!SetThreadPriority(thread,desired?THREAD_PRIORITY_ABOVE_NORMAL:p->base))return 0;
    p->boosted=desired;
    return 1;
}
/* Retry on the executing worker after a failed restore. Preserve the saved
 * base if restoration fails; never capture a leaked boost as a new base. */
static inline int jq_priority_restore(JqPriorityState* p,HANDLE current)
{
    if(!p->boosted)return 1;
    if(!SetThreadPriority(current,p->base)){p->disabled=1;return 0;}
    p->boosted=0;
    return 1;
}
#endif
