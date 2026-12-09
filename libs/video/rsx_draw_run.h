#ifndef PS3RECOMP_RSX_DRAW_RUN_H
#define PS3RECOMP_RSX_DRAW_RUN_H
#include <stdint.h>
#include <stddef.h>

/* Non-incrementing DRAW_INDEX_ARRAY words encode (count - 1) in the
 * high byte and the first element in the low 24 bits. Select the largest
 * contiguous prefix ending on a triangle boundary, without splitting any
 * guest word. Never wrap the 24-bit start field or exceed the caller's cap.
 * No state or guest data is modified on rejection. */
static inline uint32_t rsx_indexed_run_prefix(const uint8_t* src, uint32_t words,
    uint32_t max_vertices, uint32_t* first, uint32_t* vertices)
{
    if (!src || words < 2) return 0;
    uint32_t start = 0, total = 0, best_words = 0, best_count = 0;
    for (uint32_t i = 0; i < words; ++i) {
        const uint8_t* p = src + (size_t)i * 4u;
        const uint32_t n = (uint32_t)p[0] + 1u;
        const uint32_t at = ((uint32_t)p[1] << 16) |
                            ((uint32_t)p[2] << 8) | p[3];
        if (!i) start = at;
        else if (at != start + total) break;
        if (n > max_vertices - total || n > 0x1000000u - at) break;
        total += n;
        if (i && total % 3u == 0) {
            best_words = i + 1u;
            best_count = total;
        }
    }
    if (best_words) {
        *first = start;
        *vertices = best_count;
    }
    return best_words;
}
/* Unlike triangles, the current CPU quad path discards incomplete quads
 * per DRAW_INDEX_ARRAY word. Only combine when EVERY original word is a
 * whole quad list. Never concatenate incomplete words to make new quads. */
static inline uint32_t rsx_indexed_quad_run_prefix(const uint8_t* src,
    uint32_t words,uint32_t max_vertices,uint32_t* first,uint32_t* vertices)
{
    if(!src||words<2||!first||!vertices)return 0;
    uint32_t start=0,total=0,used=0;
    for(uint32_t i=0;i<words;i++){
        const uint8_t* p=src+(size_t)i*4u;
        uint32_t n=(uint32_t)p[0]+1u;
        uint32_t at=((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
        if(!i)start=at;
        if((n&3u)||at!=start+total||n>max_vertices-total||
           n>0x1000000u-at)break;
        total+=n;used=i+1u;
    }
    if(used<2)return 0;
    *first=start;*vertices=total;
    return used;
}
#endif
