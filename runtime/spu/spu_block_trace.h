#ifndef PS3RECOMP_SPU_BLOCK_TRACE_H
#define PS3RECOMP_SPU_BLOCK_TRACE_H
/* Only included by diagnostic generated TUs. Count visits to known lifted
 * entry/branch-target checkpoints; this is NOT periodic CPU-time sampling.
 * Per-thread/TU stride limits trace size but may alias repeated patterns. */
#include "spu_context.h"
#include "../../include/ps3emu/ps3_ftrace.h"
static inline void spu_block_trace_visit(const spu_context* ctx,uint32_t canonical_pc)
{
    if(!PS3_FT_ON())return;
    static SPU_THREAD_LOCAL unsigned every,remaining;
    if(!every){
        const char* e=getenv("SPU_BLOCK_TRACE_EVERY");
        char* end=NULL;
        unsigned long n=e?strtoul(e,&end,10):0;
        every=e&&*e&&end&&!*end&&n>0&&n<=1000000u?(unsigned)n:64u;
    }
    if(remaining){--remaining;return;}
    remaining=every-1u;
    const uint64_t t=ps3_ft_now();
    ps3_ft_span(PS3_FT_SPU_CHECKPOINT,ps3_ft_host_tid(),(uint32_t)ctx->image_id,canonical_pc,t,t);
}
#endif
