#ifndef PS3RECOMP_GCM_FIFO_PACKET_MAP_H
#define PS3RECOMP_GCM_FIFO_PACKET_MAP_H

#include <stdint.h>

/* Check the first argument in each touched 1 MiB IO page. Within a stable
 * mapping gcm_io2ea preserves the low 20 address bits; only the first
 * argument of a page can translate to the zero (unmapped) sentinel.
 * Keep the original modulo-32-bit offset arithmetic, including unaligned
 * inputs. This is preflight only: callers retain PUT/ring and side-effect
 * checks and the guest must not remap a published packet during execution. */
static inline int gcm_fifo_arguments_mapped(uint32_t get, uint32_t count,
                                            uint32_t (*translate)(uint32_t))
{
    uint32_t io = get + 4u;
    while (count) {
        if (!translate(io)) return 0;
        const uint32_t words = ((0xFFFFFu - (io & 0xFFFFFu)) >> 2) + 1u;
        if (count <= words) return 1;
        count -= words;
        io += words * 4u;
    }
    return 1;
}

#endif
