#ifndef PS3RECOMP_RSX_VP_UPLOAD_H
#define PS3RECOMP_RSX_VP_UPLOAD_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "rsx_vp_generation.h"

/* Full 32-word contiguous legacy VP uploads only. Guest words are big endian,
 * the program store is little endian. Decode a run, compare once, and
 * publish cursor/dirty/high-water state once. Leave short or out-of-range
 * runs untouched for the existing per-word path. Source and store do not
 * overlap (guest FIFO versus renderer state). */
static inline int rsx_vp_upload_words_tracked(uint8_t* store, size_t capacity,
                                      uint32_t* cursor, uint32_t* used,
                                      int* dirty, const uint8_t* src,
                                      uint32_t count, rsx_vp_generation* generation)
{
    if (count != 32u || *cursor > capacity ||
        128u > capacity - *cursor || *cursor > UINT32_MAX - 128u)
        return 0;
    uint8_t decoded[128];
    const uint32_t bytes = 128u;
    for (uint32_t i = 0; i < bytes; i += 4u) {
        decoded[i] = src[i + 3];
        decoded[i + 1] = src[i + 2];
        decoded[i + 2] = src[i + 1];
        decoded[i + 3] = src[i];
    }
    if (memcmp(store + *cursor, decoded, bytes)) {
        memcpy(store + *cursor, decoded, bytes);
        rsx_vp_generation_mark(generation,*cursor,bytes);
        *dirty = 1;
    }
    *cursor += bytes;
    if (*cursor > *used) {
        *used = *cursor;
        *dirty = 1;
    }
    return 1;
}
static inline int rsx_vp_upload_words(uint8_t* store, size_t capacity,
    uint32_t* cursor, uint32_t* used, int* dirty, const uint8_t* src, uint32_t count)
{
    return rsx_vp_upload_words_tracked(store,capacity,cursor,used,dirty,src,count,NULL);
}
#endif
