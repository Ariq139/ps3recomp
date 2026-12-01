#ifndef PS3RECOMP_JQ_SYNC_SNAPSHOT_H
#define PS3RECOMP_JQ_SYNC_SNAPSHOT_H

/* Pool lock held. A tag with no pending work cannot extend this wait, and
 * the last pending serial is enough to cover every outstanding job at
 * entry, even when newer jobs have already completed out of order. Keep
 * the submitted-counter path for tracing, which records the full watermark.
 * Like the existing tag lists, this assumes monotonic 64-bit serials. */
static inline uint32_t jq_snapshot_pending(const JqState* q, uint32_t mask,
                                           uint64_t target[32])
{
    mask &= q->pending_tag_mask;
    for (uint32_t m = mask, tag = 0; m; m >>= 1, ++tag)
        if (m & 1u) target[tag] = q->tag_tail[tag]->tag_serial;
    return mask;
}

#endif
