#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include "../runtime/spu/spu_dma_repeat_config.h"
static unsigned expected_limit;
static unsigned long long expected_seconds,expected_backoff;
static int64_t expected_log;
static void* worker(void* arg)
{
    (void)arg;
    static _Thread_local spu_dma_repeat_config c;
    assert(!c.initialized);
    for(unsigned i=0;i<10000;++i){
        spu_dma_repeat_config_init(&c);
        assert(c.initialized&&c.limit==expected_limit&&c.seconds==expected_seconds&&
               c.backoff_ms==expected_backoff&&c.log==expected_log);
    }
    return NULL;
}
static void run(unsigned limit,unsigned long long secs,unsigned long long backoff,int64_t log)
{
    expected_limit=limit;expected_seconds=secs;expected_backoff=backoff;expected_log=log;
    pthread_t threads[6];
    for(unsigned i=0;i<6;++i)assert(!pthread_create(&threads[i],NULL,worker,NULL));
    for(unsigned i=0;i<6;++i)assert(!pthread_join(threads[i],NULL));
}
int main(void)
{
    assert(!unsetenv("SPU_DMA_REPEAT_LIMIT")&&!unsetenv("SPU_DMA_REPEAT_SECS")&&
           !unsetenv("SPU_DMA_REPEAT_BACKOFF_MS")&&!unsetenv("SPU_DMA_REPEAT_LOG"));
    run(256,30,2,0);
    assert(!setenv("SPU_DMA_REPEAT_LIMIT","0x200",1)&&!setenv("SPU_DMA_REPEAT_SECS","45",1)&&
           !setenv("SPU_DMA_REPEAT_BACKOFF_MS","5",1)&&!setenv("SPU_DMA_REPEAT_LOG","20",1));
    run(512,45,5,20);
    assert(!setenv("SPU_DMA_REPEAT_LIMIT","0",1)&&!setenv("SPU_DMA_REPEAT_SECS","0",1)&&
           !setenv("SPU_DMA_REPEAT_BACKOFF_MS","0",1)&&!setenv("SPU_DMA_REPEAT_LOG","0",1));
    run(0,0,0,0);
    puts("PASS: six worker-local configurations, defaults/overrides/zero, 180,000 cached reads");
    return 0;
}
