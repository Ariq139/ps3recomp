#ifndef PS3RECOMP_RSX_TEXTURE_SNAPSHOT_H
#define PS3RECOMP_RSX_TEXTURE_SNAPSHOT_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    RSX_TEX_CACHE_SPARSE,
    RSX_TEX_CACHE_EXACT,
    RSX_TEX_CACHE_BYPASS
} rsx_tex_cache_mode;

static inline rsx_tex_cache_mode rsx_tex_mode(int nocache, int exact)
{
    return nocache ? RSX_TEX_CACHE_BYPASS :
           exact ? RSX_TEX_CACHE_EXACT : RSX_TEX_CACHE_SPARSE;
}

typedef struct {
    uint8_t* bytes;
    size_t size;
    uint32_t face_bytes, stride, faces;
} rsx_tex_snapshot;

/* The guest address arithmetic must not wrap; cube gaps are not copied. */
static inline int rsx_tex_snapshot_span(uint32_t off, uint32_t face_bytes,
                                       uint32_t stride, uint32_t faces)
{
    if (!face_bytes || (faces != 1u && faces != 6u) || stride < face_bytes)
        return 0;
    return (uint64_t)off + (uint64_t)(faces - 1u) * stride + face_bytes
        <= UINT64_C(0x100000000);
}

static inline void rsx_tex_snapshot_release(rsx_tex_snapshot* s, size_t* total)
{
    free(s->bytes);
    *total -= s->size;
    memset(s, 0, sizeof(*s));
}

/* Caller checks that each source face is readable. The packed copy is also
 * the decoder input, so the cache tracks bytes actually submitted to upload. */
static inline int rsx_tex_snapshot_capture(rsx_tex_snapshot* s, size_t* total,
    size_t budget, const uint8_t* src, uint32_t face_bytes, uint32_t stride,
    uint32_t faces)
{
    rsx_tex_snapshot_release(s, total);
    if (!src || !rsx_tex_snapshot_span(0, face_bytes, stride, faces)) return 0;
    const uint64_t bytes = (uint64_t)face_bytes * faces;
    if (*total > budget || bytes > budget - *total) return 0;
    s->bytes = (uint8_t*)malloc((size_t)bytes);
    if (!s->bytes) return 0;
    for (uint32_t f = 0; f < faces; ++f)
        memcpy(s->bytes + (size_t)f * face_bytes, src + (size_t)f * stride,
               face_bytes);
    s->size = (size_t)bytes;
    s->face_bytes = face_bytes;
    s->stride = stride;
    s->faces = faces;
    *total += s->size;
    return 1;
}

static inline int rsx_tex_snapshot_matches(const rsx_tex_snapshot* s,
    const uint8_t* src, uint32_t face_bytes, uint32_t stride, uint32_t faces)
{
    if (!s->bytes || !src || s->face_bytes != face_bytes ||
        s->stride != stride || s->faces != faces) return 0;
    for (uint32_t f = 0; f < faces; ++f)
        if (memcmp(s->bytes + (size_t)f * face_bytes,
                   src + (size_t)f * stride, face_bytes)) return 0;
    return 1;
}

#endif
