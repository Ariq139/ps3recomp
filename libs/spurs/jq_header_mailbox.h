#ifndef PS3RECOMP_JQ_HEADER_MAILBOX_H
#define PS3RECOMP_JQ_HEADER_MAILBOX_H
/* Include after JqTask and JQ_ALLOC_HEADER_CLASS. Exact-size shared-image
 * headers must never satisfy an inline-image allocation (or vice versa). */
#define JQ_MAILBOX_INLINE_CLASSES 5u
#define JQ_MAILBOX_HEADER_SLOT JQ_MAILBOX_INLINE_CLASSES
#define JQ_MAILBOX_CLASSES (JQ_MAILBOX_INLINE_CLASSES+1u)
static inline unsigned jq_mailbox_slot(unsigned c,int header_enabled)
{
    if(c<JQ_MAILBOX_INLINE_CLASSES)return c;
    if(c==JQ_ALLOC_HEADER_CLASS&&header_enabled)return JQ_MAILBOX_HEADER_SLOT;
    return JQ_MAILBOX_CLASSES;
}
static inline JqTask* jq_mailbox_take(_Atomic(JqTask*)* p)
{
    if(!atomic_load_explicit(p,memory_order_relaxed))return NULL;
    return atomic_exchange_explicit(p,NULL,memory_order_acq_rel);
}
static inline int jq_mailbox_offer(_Atomic(JqTask*)* p,JqTask* t)
{
    JqTask* empty=NULL;
    return atomic_compare_exchange_strong_explicit(p,&empty,t,
                 memory_order_release,memory_order_relaxed);
}
#endif
