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
#endif
#endif
