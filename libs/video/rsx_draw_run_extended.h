#ifndef PS3RECOMP_RSX_DRAW_RUN_EXTENDED_H
#define PS3RECOMP_RSX_DRAW_RUN_EXTENDED_H
#include "rsx_draw_run.h"
#include <string.h>

#define RSX_DRAW_PAIR_MAX_WORDS 48u
#define RSX_DRAW_PAIR_COUNT_MASK 0x1ffc0000u
#define RSX_DRAW_PAIR_MAX_VERTICES 12288u

/* Cheap state/capacity checks already required by the ordinary raw draw
 * path. Run these before feedback/address scans only on speculative runs. */
static inline int rsx_raw_run_preflight(int ready, int shader, int raw_enabled,
    uint32_t count, uint32_t used, uint32_t capacity)
{
    return ready && shader && raw_enabled && count &&
        used <= capacity && count <= capacity - used;
}

static inline uint32_t rsx_draw_pair_be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

/* Caller bounds available bytes by published PUT and one mapped IO page.
 * src starts at the first packet's arguments (header excluded). Accept
 * exactly two complete matching nonincrementing packets, with whole
 * triangles at their boundary. Never return a partial combined prefix. */
static inline uint32_t rsx_indexed_packet_pair(const uint8_t* src, size_t available,
    uint32_t header, uint32_t first_words, uint8_t* combined, uint32_t* second_words)
{
    if (!src || !combined || !second_words || !first_words ||
        first_words >= RSX_DRAW_PAIR_MAX_WORDS ||
        (header & 0xe0030003u) != 0x40000000u ||
        ((header & RSX_DRAW_PAIR_COUNT_MASK) >> 18) != first_words) return 0;
    const size_t next = (size_t)first_words * 4u;
    if (available < next + 4u) return 0;
    const uint32_t h = rsx_draw_pair_be32(src + next);
    if ((h & ~RSX_DRAW_PAIR_COUNT_MASK) != (header & ~RSX_DRAW_PAIR_COUNT_MASK)) return 0;
    const uint32_t n = (h & RSX_DRAW_PAIR_COUNT_MASK) >> 18;
    if (!n || n > RSX_DRAW_PAIR_MAX_WORDS - first_words ||
        available < next + 4u + (size_t)n * 4u) return 0;
    uint32_t boundary = 0;
    for (uint32_t i = 0; i < first_words; ++i) boundary += (uint32_t)src[i * 4u] + 1u;
    if (boundary % 3u) return 0;
    memcpy(combined, src, next);
    memcpy(combined + next, src + next + 4u, (size_t)n * 4u);
    uint32_t first, vertices;
    const uint32_t total = first_words + n;
    if (rsx_indexed_run_prefix(combined, total, RSX_DRAW_PAIR_MAX_VERTICES,
                               &first, &vertices) != total) return 0;
    *second_words = n;
    return total;
}
#endif
