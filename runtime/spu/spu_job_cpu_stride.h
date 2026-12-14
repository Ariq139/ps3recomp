#ifndef PS3RECOMP_SPU_JOB_CPU_STRIDE_H
#define PS3RECOMP_SPU_JOB_CPU_STRIDE_H
#include <stdint.h>
/* Diagnostic-only, worker-private. Keep separate sample phases for up to
 * 64 image IDs; never evict a hot counter on a collision. If full, new IDs
 * share a fallback stride. No clocks, allocation, or shared state here. */
#define SPU_JOB_CPU_IMAGE_SLOTS 64u
typedef struct { int image; unsigned used,remaining; } spu_job_cpu_image;
typedef struct {
    spu_job_cpu_image images[SPU_JOB_CPU_IMAGE_SLOTS];
    unsigned fallback_remaining;
} spu_job_cpu_stride;
static inline int spu_job_cpu_tick(unsigned* remaining,unsigned every)
{
    if(!every)return 0;
    if(*remaining){--*remaining;return 0;}
    *remaining=every-1u;
    return 1;
}
static inline int spu_job_cpu_sample_image(spu_job_cpu_stride* state,int image,unsigned every)
{
    if(!every)return 0;
    if(every==1)return 1;
    uint32_t hash=(uint32_t)image*UINT32_C(0x9e3779b1);
    unsigned slot=(hash^(hash>>16))&(SPU_JOB_CPU_IMAGE_SLOTS-1u);
    for(unsigned i=0;i<SPU_JOB_CPU_IMAGE_SLOTS;++i){
        spu_job_cpu_image* p=&state->images[slot];
        if(!p->used){p->image=image;p->used=1;}
        if(p->image==image)return spu_job_cpu_tick(&p->remaining,every);
        slot=(slot+1u)&(SPU_JOB_CPU_IMAGE_SLOTS-1u);
    }
    return spu_job_cpu_tick(&state->fallback_remaining,every);
}
#endif
