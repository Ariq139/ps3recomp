#ifndef PS3RECOMP_JQ_IMAGE_DIRECTORY_H
#define PS3RECOMP_JQ_IMAGE_DIRECTORY_H
/* Included after JqImage. All operations are under the existing JQ lock.
 * refs counts active users only. An idle slot owns its snapshot until evicted.
 * The caller always compares full guest bytes after pinning a candidate. */
#define JQ_IDLE_IMAGE_MAX 65536u

/* Four ways within the original fixed directory capacity. Select under
 * the resource lock; pinned evictees remain owned by their users. */
static inline unsigned jq_directory_choose(JqImage** slots,unsigned hash,
    unsigned ways,uint32_t ea,uint32_t size)
{
    const unsigned first=hash & ~(ways-1u);
    unsigned empty=ways,idle=ways;
    for(unsigned i=0;i<ways;++i) {
        JqImage* p=slots[first+i];
        if(p && p->ea==ea && p->size==size && p->refs!=UINT32_MAX)
            return first+i;
        if(!p && empty==ways)empty=i;
        else if(p && !p->refs && idle==ways)idle=i;
    }
    if(empty!=ways)return first+empty;
    if(idle!=ways)return first+idle;
    return hash;
}
static inline int jq_directory_keep(const JqImage* image, int persist, int stopping)
{
    return persist && !stopping && image->size <= JQ_IDLE_IMAGE_MAX;
}
static inline int jq_directory_drop(JqImage** slots, JqImage* image, int persist, int stopping)
{
    if (--image->refs) return 0;
    if (slots[image->slot] == image) {
        if (jq_directory_keep(image, persist, stopping)) return 0;
        slots[image->slot] = NULL;
    }
    return 1;
}
static inline JqImage* jq_directory_publish(JqImage** slots, JqImage* image, int stopping)
{
    if (stopping) return NULL;
    JqImage* old = slots[image->slot];
    slots[image->slot] = image;
    return old && !old->refs ? old : NULL;
}
static inline JqImage* jq_directory_detach(JqImage** slots, unsigned slot)
{
    JqImage* old = slots[slot];
    slots[slot] = NULL;
    return old && !old->refs ? old : NULL;
}
#endif
