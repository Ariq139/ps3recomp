#ifndef PS3RECOMP_RSX_VP_GENERATION_H
#define PS3RECOMP_RSX_VP_GENERATION_H
#include <stdint.h>
#include <string.h>

/* 256-byte granularity: conservative invalidation of any shader sharing a
 * changed block. A zero epoch means untracked: ALWAYS use exact comparison.
 * Only the serialized, lifetime-stable command walker opts in. */
#define RSX_VP_GEN_BLOCK 256u
#define RSX_VP_GEN_BLOCKS 64u
typedef struct rsx_vp_generation {
    uint64_t epoch, revision;
    uint64_t changed[RSX_VP_GEN_BLOCKS];
} rsx_vp_generation;
static inline void rsx_vp_generation_init(rsx_vp_generation* g,uint64_t epoch) {
    memset(g,0,sizeof(*g)); g->epoch=epoch;
}
static inline void rsx_vp_generation_mark(rsx_vp_generation* g,uint32_t start,uint32_t bytes) {
    if (!g || !g->epoch || !bytes) return;
    if(start>=RSX_VP_GEN_BLOCK*RSX_VP_GEN_BLOCKS ||
       bytes>RSX_VP_GEN_BLOCK*RSX_VP_GEN_BLOCKS-start || g->revision==UINT64_MAX) {
        g->epoch=0; return;
    }
    uint64_t rev=++g->revision;
    for(uint32_t i=start/RSX_VP_GEN_BLOCK;i<=(start+bytes-1)/RSX_VP_GEN_BLOCK;i++)
        g->changed[i]=rev;
}
static inline int rsx_vp_generation_unchanged(const rsx_vp_generation* g,
    uint64_t epoch,uint64_t revision,uint32_t start,uint32_t bytes) {
    if (!epoch || g->epoch!=epoch || revision>g->revision || !bytes ||
        start>=RSX_VP_GEN_BLOCK*RSX_VP_GEN_BLOCKS ||
        bytes>RSX_VP_GEN_BLOCK*RSX_VP_GEN_BLOCKS-start) return 0;
    if (revision==g->revision) return 1;
    for(uint32_t i=start/RSX_VP_GEN_BLOCK;i<=(start+bytes-1)/RSX_VP_GEN_BLOCK;i++)
        if(g->changed[i]>revision) return 0;
    return 1;
}
#endif
