#ifndef PS3RECOMP_JQ_TASK_RETIRE_H
#define PS3RECOMP_JQ_TASK_RETIRE_H

/* The caller owns the task, has released its guest descriptor, and holds
 * the JQ pool lock. Drop the image reference and optionally publish the
 * private task allocation to its size class in one critical section.
 * The caller must save the image pointer before publication and not touch
 * the recycled task after unlocking: another submitter may already own it. */
enum { JQ_RETIRE_FREE_IMAGE = 1u, JQ_RETIRE_RECYCLED = 2u };

static inline unsigned jq_retire_locked(JqTask* t, unsigned c, int recycle,
                                         int persist, int stopping)
{
    unsigned result = 0;
    if (t->image && jq_directory_drop(s_jq_images, t->image, persist, stopping))
        result |= JQ_RETIRE_FREE_IMAGE;
    if (recycle && !stopping && s_alloc_count[c] < JQ_ALLOC_PER_CLASS) {
        t->next = s_alloc_free[c];
        s_alloc_free[c] = t;
        ++s_alloc_count[c];
        result |= JQ_RETIRE_RECYCLED;
    }
    return result;
}

#endif
