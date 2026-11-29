#ifndef PS3RECOMP_SYS_EVENT_RING_H
#define PS3RECOMP_SYS_EVENT_RING_H
/* All live queue cursors are in [0,capacity), capacity is 1..127, and the
 * queue lock protects them. No integer division is necessary. */
static inline int sys_event_ring_next(int cursor, int capacity)
{
    ++cursor;
    return cursor == capacity ? 0 : cursor;
}
#endif
