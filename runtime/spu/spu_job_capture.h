#ifndef PS3RECOMP_SPU_JOB_CAPTURE_H
#define PS3RECOMP_SPU_JOB_CAPTURE_H

/* Capture-only build. No hooks or TLS probes in ordinary builds. */
#if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
#include "spu_workload.h"
#ifdef __cplusplus
extern "C" {
#endif
extern SPU_THREAD_LOCAL spu_context* spu_capture_owner;
int spu_job_capture_requested(void);
void spu_job_capture_begin(spu_context*, const uint8_t*, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, unsigned, const spu_job_abi*);
void spu_job_capture_end(spu_context*, int, int, uint32_t, uint32_t, int, uint32_t);
void spu_job_capture_channel(spu_context*, uint32_t, uint32_t, uint32_t);
void spu_job_capture_transfer(spu_context*, uint32_t, uint32_t, uint64_t,
    uint32_t, const uint8_t*);
void spu_job_capture_cmd_done(spu_context*);
#ifdef __cplusplus
}
#endif
#define SPU_CAP_BEGIN(...) spu_job_capture_begin(__VA_ARGS__)
#define SPU_CAP_END(...) spu_job_capture_end(__VA_ARGS__)
#define SPU_CAP_CHANNEL(c,k,ch,v) do { if (spu_capture_owner==(c)) \
    spu_job_capture_channel((c),(k),(ch),(v)); } while (0)
#define SPU_CAP_TRANSFER(c,cmd,lsa,ea,n,p) do { if (spu_capture_owner==(c)) \
    spu_job_capture_transfer((c),(cmd),(lsa),(ea),(n),(p)); } while (0)
#define SPU_CAP_CMD_DONE(c) do { if (spu_capture_owner==(c)) \
    spu_job_capture_cmd_done(c); } while (0)
#else
#define spu_job_capture_requested() 0
#define SPU_CAP_BEGIN(...) ((void)0)
#define SPU_CAP_END(...) ((void)0)
#define SPU_CAP_CHANNEL(...) ((void)0)
#define SPU_CAP_TRANSFER(...) ((void)0)
#define SPU_CAP_CMD_DONE(...) ((void)0)
#endif
#endif
