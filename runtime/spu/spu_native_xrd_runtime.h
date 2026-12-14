#ifndef PS3RECOMP_SPU_NATIVE_XRD_RUNTIME_H
#define PS3RECOMP_SPU_NATIVE_XRD_RUNTIME_H
#include "spu_native_job_registry.h"
#include "spu_workload.h"
#if defined(PS3RECOMP_XRD_NATIVE_JOBS) && PS3RECOMP_XRD_NATIVE_JOBS
/* Private staged JQ jobs only. Decline means no native DMA or writes;
 * failure is terminal. The existing manager owns completion and cleanup. */
int spu_xrd_native_wanted(uint64_t fp,uint32_t size);
enum spu_native_job_result spu_xrd_native_run_staged(spu_context* ctx,
    const spu_native_job_invocation* job,const spu_job_abi* abi,int* halted);
/* Runtime-provided ordinary RAM query and synchronous MFC submission.
 * Neither API is available to guest code. Range checks never commit pages. */
int spu_xrd_native_ram(uint32_t ea,uint32_t bytes,int writing);
int spu_xrd_native_dma(spu_context* ctx,uint32_t lsa,uint32_t ea,uint32_t bytes,uint32_t tag,uint32_t cmd);
#if defined(PS3RECOMP_XRD_LIVE_JOBS) && PS3RECOMP_XRD_LIVE_JOBS
/* Separate experimental graphics DMA transport. The GCM window is
 * registered by the initialized GCM owner, never inferred from an EA. */
void spu_xrd_native_rsx_window(uint32_t base,uint32_t bytes);
int spu_xrd_native_live_ram(uint32_t ea,uint32_t bytes,int writing);
const uint8_t* spu_xrd_native_live_peek(uint32_t ea,uint32_t bytes);
int spu_xrd_native_live_ready(spu_context* ctx);
int spu_xrd_native_live_dma(spu_context* ctx,uint32_t lsa,uint32_t ea,uint32_t bytes,uint32_t tag,uint32_t cmd);
int spu_xrd_native_live_finish(spu_context* ctx);
#endif
#endif
#endif
