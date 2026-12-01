#ifndef PS3RECOMP_RSX_SURFACE_MEMBERSHIP_H
#define PS3RECOMP_RSX_SURFACE_MEMBERSHIP_H
#include <stdint.h>
#include <string.h>

/* Exact, phase-local membership of resident nonzero surface addresses.
 * A negative result is valid only while the resident address set is unchanged.
 * A positive result still requires the original slot/alias selection logic.
 * Overflow disables filtering rather than risking a false negative. */
#define RSX_SURFACE_MEMBERSHIP_CAPACITY 128u
typedef struct {
    uint32_t keys[RSX_SURFACE_MEMBERSHIP_CAPACITY];
    int saturated;
} rsx_surface_membership;

static inline void rsx_surface_membership_reset(rsx_surface_membership* set)
{
    memset(set, 0, sizeof(*set));
}

static inline uint32_t rsx_surface_membership_bucket(uint32_t key)
{
    key ^= key >> 16;
    key *= 0x7feb352du;
    key ^= key >> 15;
    return key & (RSX_SURFACE_MEMBERSHIP_CAPACITY - 1u);
}

static inline void rsx_surface_membership_add(rsx_surface_membership* set, uint32_t key)
{
    if (!key || set->saturated) return;
    uint32_t slot = rsx_surface_membership_bucket(key);
    for (uint32_t n = 0; n < RSX_SURFACE_MEMBERSHIP_CAPACITY; ++n) {
        if (set->keys[slot] == key) return;
        if (!set->keys[slot]) { set->keys[slot] = key; return; }
        slot = (slot + 1u) & (RSX_SURFACE_MEMBERSHIP_CAPACITY - 1u);
    }
    set->saturated = 1;
}

static inline int rsx_surface_membership_maybe_contains(const rsx_surface_membership* set,
                                                        uint32_t key)
{
    if (!set || set->saturated) return 1;
    if (!key) return 0;
    uint32_t slot = rsx_surface_membership_bucket(key);
    for (uint32_t n = 0; n < RSX_SURFACE_MEMBERSHIP_CAPACITY; ++n) {
        if (set->keys[slot] == key) return 1;
        if (!set->keys[slot]) return 0;
        slot = (slot + 1u) & (RSX_SURFACE_MEMBERSHIP_CAPACITY - 1u);
    }
    return 0;
}
#endif
