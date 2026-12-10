/* Exact hook headers, mocked platform/coherency/trace APIs. This is not a
 * native wait, reservation or generated-title integration test. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SPU_CONTEXT_H
#define SPU_COHERENCY_H
#define PS3RECOMP_WIN32_COMPAT_H
#define PS3EMU_PS3_FTRACE_H
#define SPU_THREAD_LOCAL _Thread_local
#define PS3_FT_SPU_CHECKPOINT 45
#define PS3_FT_SPU_DMA_POLL_WAIT 46
static int tracing;
#define PS3_FT_ON() tracing
typedef struct { int image_id; } spu_context;
typedef struct { void (*wake)(void*); void* opaque; } spu_coh_watch;
static spu_coh_watch* active;
static unsigned locks,wakes,sleeps,waits,clock_reads,records;
static int signal_on_arm,signal_on_wait;
static uint32_t kinds[16],values[16];
static void spu_lockline_lock(void){assert(!locks++);}
static void spu_lockline_unlock(void){assert(locks--==1);}
static void WakeByAddressAll(void* p){assert(*(uint32_t*)p==1&&locks==1);++wakes;}
static void fire(void){for(unsigned i=0;i<4;i++)active->wake(active->opaque);}
static void spu_coh_watch_add(spu_coh_watch* w,uint32_t ea,void (*wake)(void*),void* opaque)
{
    assert(!active&&locks==1&&ea==0x20000);w->wake=wake;w->opaque=opaque;active=w;
    if(signal_on_arm)fire();
}
static void spu_coh_watch_remove(spu_coh_watch* w){assert(active==w&&locks==1);active=NULL;}
static int WaitOnAddress(void* p,void* expected,size_t size,unsigned ms)
{
    assert(!locks&&active&&size==4&&ms==1&&*(uint32_t*)p==0&&*(uint32_t*)expected==0);++waits;
    if(signal_on_wait){spu_lockline_lock();fire();spu_lockline_unlock();}
    return 1;
}
static void Sleep(unsigned ms){assert(ms==1&&!locks&&!active);++sleeps;}
static uint64_t ps3_ft_now(void){return ++clock_reads;}
static uint32_t ps3_ft_host_tid(void){return 7;}
static void ps3_ft_span(int k,uint32_t who,uint32_t image,uint32_t b,uint64_t lo,uint64_t hi)
{
    assert(records<16&&who==7&&image==20489&&hi>=lo);kinds[records]=k;values[records++]=b;
}
#include "../runtime/spu/spu_dma_poll_wait.h"
#include "../runtime/spu/spu_block_trace.h"
int main(void)
{
    assert(!setenv("SPU_DMA_POLL_TRACE","1",1));assert(!setenv("SPU_BLOCK_TRACE_EVERY","3",1));
    spu_context ctx={20489};
    spu_dma_poll_backoff(20489,0x20000,0);spu_block_trace_visit(&ctx,0x40);
    assert(sleeps==1&&!records&&!clock_reads);
    tracing=1;
    spu_dma_poll_backoff(20489,0x20000,0);
    spu_dma_poll_backoff(20489,0x20000,1);assert(waits==1&&!wakes);
    signal_on_arm=1;spu_dma_poll_backoff(20489,0x20000,1);assert(waits==1&&wakes==1);
    signal_on_arm=0;signal_on_wait=1;spu_dma_poll_backoff(20489,0x20000,1);assert(waits==2&&wakes==2);
    assert(records==4&&values[0]==0&&values[1]==1&&values[2]==2&&values[3]==2);
    assert(!active&&!locks);
    for(unsigned i=0;i<8;i++)spu_block_trace_visit(&ctx,0x40+4*i);
    assert(records==7&&values[4]==0x40&&values[5]==0x4c&&values[6]==0x58);
    assert(kinds[0]==46&&kinds[4]==45&&clock_reads==11);
    assert(spu_dma_poll_range(0x20000,0x1000,16,0x40));
    assert(!spu_dma_poll_range(0x2007f,0x100f,16,0x40));
    puts("PASS: notification-before/during-park, one-shot wake, trace modes and checkpoint stride");
    return 0;
}
