#ifndef PS3RECOMP_SPU_DMA_POLL_WAIT_H
#define PS3RECOMP_SPU_DMA_POLL_WAIT_H
/* A write notification is only a hint to retry the ordinary GET. Do not
 * infer a value, complete a tag, or read possibly unmapped guest memory here.
 * Existing coherence watches mark lines permanently in the reservation bitmap;
 * restrict this experiment to small, single-line ordinary-memory GETs. */
#include <stdint.h>
#include "spu_coherency.h"
#include "../platform/win32_compat.h"
#include "../../include/ps3emu/ps3_ftrace.h"

static inline int spu_dma_poll_range(uint64_t ea,uint32_t lsa,uint32_t size,uint32_t cmd)
{
    return cmd==0x40u && ea>=0x10000u && ea<0x10000000u &&
        size && size<=16u && ea+size<=0x10000000u &&
        ((ea&127u)+size)<=128u && lsa<0x40000u &&
        size<=0x40000u-lsa && ((ea^lsa)&15u)==0;
}

/* The callback runs under the coherence lock. The waiter never holds that
 * lock while sleeping. Removal under the same lock makes the stack-owned
 * watch and flag safe to destroy after return. */
static inline void spu_dma_poll_written(void* opaque)
{
    uint32_t* fired=(uint32_t*)opaque;
    /* Callbacks are serialized under the coherence lock; the armed flag
     * cannot be reset until this watch is disarmed. Only the first write
     * needs an OS wake. WaitOnAddress still compares against zero. */
    if(!__atomic_load_n(fired,__ATOMIC_RELAXED)){
        __atomic_store_n(fired,1u,__ATOMIC_RELEASE);
        WakeByAddressAll(fired);
    }
}
static inline void spu_dma_poll_arm(spu_coh_watch* watch,uint32_t ea,uint32_t* fired)
{
    __atomic_store_n(fired,0u,__ATOMIC_RELAXED);
    spu_lockline_lock();
    spu_coh_watch_add(watch,ea,spu_dma_poll_written,fired);
    spu_lockline_unlock();
}
static inline void spu_dma_poll_disarm(spu_coh_watch* watch)
{
    spu_lockline_lock();
    spu_coh_watch_remove(watch);
    spu_lockline_unlock();
}
static inline int spu_dma_poll_wait_hint(uint32_t ea)
{
    spu_coh_watch watch;
    uint32_t fired=0,expected=0;
    spu_dma_poll_arm(&watch,ea,&fired);
    /* The flag closes the notification-before-park race. A write before
     * arming, an uninstrumented writer, or a spurious wake merely causes
     * another normal DMA after the same 1 ms timeout request. */
    if (!__atomic_load_n(&fired,__ATOMIC_ACQUIRE))
        (void)WaitOnAddress(&fired,&expected,sizeof(fired),1);
    spu_dma_poll_disarm(&watch);
    return __atomic_load_n(&fired,__ATOMIC_ACQUIRE)!=0;
}
/* Diagnostic only: elapsed includes watch registration/removal and host
 * parking, not a proof that the guest's polling condition is satisfied. */
static inline void spu_dma_poll_backoff(uint32_t image,uint32_t ea,int watch)
{
    static int mode=-1;
    int trace=__atomic_load_n(&mode,__ATOMIC_RELAXED);
    if(trace<0){
        const char* e=getenv("SPU_DMA_POLL_TRACE");
        trace=e&&!strcmp(e,"1");
        __atomic_store_n(&mode,trace,__ATOMIC_RELAXED);
    }
    const uint64_t t0=trace&&PS3_FT_ON()?ps3_ft_now():0;
    uint32_t outcome=0;
    if(watch)outcome=spu_dma_poll_wait_hint(ea)?2u:1u;
    else Sleep(1);
    if(t0)ps3_ft_span(PS3_FT_SPU_DMA_POLL_WAIT,ps3_ft_host_tid(),image,outcome,t0,ps3_ft_now());
}
#endif
