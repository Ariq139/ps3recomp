#ifndef PS3RECOMP_SPU_JOB_RESET_TAIL_H
#define PS3RECOMP_SPU_JOB_RESET_TAIL_H
/* Include after reset plan. Context fields 0..47 and the exact descriptor
 * are unconditionally written by the existing stage path before execution.
 * The manager interface and all remaining padding must still be zeroed. */
static inline int spu_job_reset_add_tail(spu_job_reset_plan* p, uint32_t desc_size)
{
    const uint32_t context = SPU_JOB_RESET_LS - 0x440u;
    const uint32_t descriptor = SPU_JOB_RESET_LS - 0x400u;
    if ((desc_size != 128 && desc_size != 256) || !p->count ||
        p->count > SPU_JOB_RESET_RANGES-2 || p->ranges[p->count-1].end > context)
        return 0;
    p->ranges[p->count++] = (spu_job_reset_range){context, context+48u};
    p->ranges[p->count++] = (spu_job_reset_range){descriptor, descriptor+desc_size};
    p->saved += 48u+desc_size;
    return 1;
}
#endif
