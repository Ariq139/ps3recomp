#ifndef PS3RECOMP_SPU_DMA_REPEAT_CONFIG_H
#define PS3RECOMP_SPU_DMA_REPEAT_CONFIG_H
#include <stdint.h>
#include <stdlib.h>
/* Caller owns this configuration (one per executing host thread). Launch
 * settings are immutable. Publish initialized only after every field is set;
 * never share a partially initialized limit/backoff/timeout between workers. */
typedef struct {
    uint32_t limit;
    unsigned long long seconds,backoff_ms;
    int64_t log;
    unsigned initialized;
} spu_dma_repeat_config;
static inline void spu_dma_repeat_config_init(spu_dma_repeat_config* c)
{
    if(c->initialized)return;
    const char* e=getenv("SPU_DMA_REPEAT_LIMIT");
    c->limit=e?(uint32_t)strtoul(e,0,0):256u;
    e=getenv("SPU_DMA_REPEAT_SECS");
    c->seconds=e?strtoull(e,0,0):30u;
    e=getenv("SPU_DMA_REPEAT_BACKOFF_MS");
    c->backoff_ms=e?strtoull(e,0,0):2u;
    e=getenv("SPU_DMA_REPEAT_LOG");
    c->log=e?atoll(e):0;
    c->initialized=1;
}
#endif
