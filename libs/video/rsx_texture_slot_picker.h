#ifndef PS3RECOMP_RSX_TEXTURE_SLOT_PICKER_H
#define PS3RECOMP_RSX_TEXTURE_SLOT_PICKER_H
#include <stdint.h>

/* Frozen priority keys for the unused slots in one submission. Successful
 * uploads/hits mark slots used; callers lazily discard those entries. A
 * failed slot mutation invalidates the picker for the rest of the batch. */
#define RSX_TEXTURE_SLOT_PICKER_CAPACITY 512u
typedef struct {
    uint64_t age;
    uint32_t slot;
    int empty;
} rsx_texture_slot_candidate;
typedef struct {
    rsx_texture_slot_candidate heap[RSX_TEXTURE_SLOT_PICKER_CAPACITY];
    uint32_t count;
} rsx_texture_slot_picker;

static inline int rsx_texture_slot_before(rsx_texture_slot_candidate a,
                                           rsx_texture_slot_candidate b)
{
    if (a.empty != b.empty) return a.empty > b.empty;
    if (!a.empty && a.age != b.age) return a.age < b.age;
    return a.slot < b.slot;
}

static inline void rsx_texture_slot_picker_reset(rsx_texture_slot_picker* p)
{
    p->count = 0;
}

static inline void rsx_texture_slot_picker_add(rsx_texture_slot_picker* p,
    uint32_t slot, uint64_t age, int empty)
{
    /* One candidate per slot; production pool has exactly this capacity. */
    rsx_texture_slot_candidate c = {age, slot, !!empty};
    uint32_t i = p->count++;
    while (i) {
        uint32_t parent = (i - 1u) / 2u;
        if (!rsx_texture_slot_before(c, p->heap[parent])) break;
        p->heap[i] = p->heap[parent];
        i = parent;
    }
    p->heap[i] = c;
}

static inline int rsx_texture_slot_picker_peek(const rsx_texture_slot_picker* p)
{
    return p->count ? (int)p->heap[0].slot : -1;
}

static inline void rsx_texture_slot_picker_pop(rsx_texture_slot_picker* p)
{
    if (!p->count) return;
    rsx_texture_slot_candidate tail = p->heap[--p->count];
    if (!p->count) return;
    uint32_t i = 0;
    while (i * 2u + 1u < p->count) {
        uint32_t child = i * 2u + 1u;
        if (child + 1u < p->count &&
            rsx_texture_slot_before(p->heap[child + 1u], p->heap[child])) ++child;
        if (!rsx_texture_slot_before(p->heap[child], tail)) break;
        p->heap[i] = p->heap[child];
        i = child;
    }
    p->heap[i] = tail;
}
#endif
