#ifndef PS3RECOMP_SPU_DMA_POLL_WAIT_H
#define PS3RECOMP_SPU_DMA_POLL_WAIT_H
/* A write notification is only a hint to retry the ordinary GET. Do not
 * infer a value, complete a tag, or read possibly unmapped guest memory here.
 * Existing coherence watches mark lines permanently in the reservation bitmap;
 * restrict this experiment to small, single-line ordinary-memory GETs. */
#include <stdint.h>
#include "spu_coherency.h"
#include "../platform/win32_compat.h"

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
    __atomic_store_n(fired,1u,__ATOMIC_RELEASE);
    WakeByAddressAll(fired);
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
#endif
