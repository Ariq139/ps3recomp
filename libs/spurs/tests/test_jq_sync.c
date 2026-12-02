/* PushSync must accept a tag mask and order outstanding jobs, without
 * dispatching that mask as a descriptor or writing through spare registers. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include "../cellSpursJq.c"

static uint8_t guest[0x4000];
uint8_t* vm_base = guest;
int g_resv_store_active;
uint32_t g_ww_lo, g_ww_hi;
void ppu_resv_break_store(uint64_t ea) { (void)ea; }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; }
int spu_coh_is_reserved(uint32_t a) { (void)a; return 0; }
void spu_coh_notify_write(uint32_t a) { (void)a; }
void spu_lockline_lock(void) {}
void spu_lockline_unlock(void) {}
s32 sys_ppu_thread_yield(void) { SwitchToThread(); return 0; }

static HANDLE job_entered, release_job, sync_done, id_done;
static LONG dispatch_calls;
int spu_workload_dispatch_job(const uint8_t* image, uint32_t image_size,
                             uint32_t job_ea, uint32_t descriptor_size)
{
    assert(image && image_size == 16);
    assert(job_ea == 0x1400 && descriptor_size == 128);
    InterlockedIncrement(&dispatch_calls);
    SetEvent(job_entered);
    assert(WaitForSingleObject(release_job, 2000) == WAIT_OBJECT_0);
    return 1;
}
int32_t ps3_guest_memory_alloc(uint32_t size,uint32_t alignment,uint32_t* out) {(void)size;(void)alignment;*out=0;return -1;}
int32_t ps3_guest_memory_free(uint32_t ea) {(void)ea;return 0;}
void spurs_job_set_spu_num(uint32_t n) {(void)n;}
void spu_workload_job_cache_thread_cleanup(void) {}
int spu_workload_dispatch_job_snapshot(const uint8_t* image,uint32_t size,uint32_t ea,uint32_t ds,const uint8_t* descriptor) {
 (void)descriptor;return spu_workload_dispatch_job(image,size,ea,ds);
}
static DWORD WINAPI submit(void* unused)
{
    (void)unused;
    assert(cellSpursJobQueuePush((CellSpursJobQueue*)(uintptr_t)0x1000,
                               (void*)(uintptr_t)0x1400, 128, 7, NULL) == 0);
    return 0;
}
static DWORD WINAPI sync_port(void* unused)
{
    (void)unused;
    assert(cellSpursJobQueuePort2PushSync(0x1200, 1u << 7, 0,
                                        0, 0x1600, 0, 0, 0) == 0);
    SetEvent(sync_done);
    return 0;
}
static DWORD WINAPI wait_id(void* unused)
{
    (void)unused;
    assert(cellSpursJobQueueWait((CellSpursJobQueue*)(uintptr_t)0x1000,1)==0);
    SetEvent(id_done);
    return 0;
}
int main(void)
{
    assert(cellSpursJobQueuePort2Create((CellSpursJobQueuePort*)(uintptr_t)0x1200,
                                      (CellSpursJobQueue*)(uintptr_t)0x1000) == 0);
    /* This exact three-register shape aborted P5's battle-loading worker. */
    assert(cellSpursJobQueuePort2PushSync(0x1200, 1u << 7, 0, 0, 0, 0, 0, 0) == 0);
    assert((s32)cellSpursJobQueuePort2PushSync(0, 1, 0, 0, 0, 0, 0, 0) ==
           (s32)CELL_SPURS_JQ_ERROR_INVALID_ARGUMENT);
    assert((s32)cellSpursJobQueuePort2PushSync(0x1300, 1, 0, 0, 0, 0, 0, 0) ==
           (s32)CELL_SPURS_JQ_ERROR_NOT_INITIALIZED);

    job_entered = CreateEvent(NULL, TRUE, FALSE, NULL);
    release_job = CreateEvent(NULL, TRUE, FALSE, NULL);
    sync_done = CreateEvent(NULL, TRUE, FALSE, NULL);
    id_done = CreateEvent(NULL, TRUE, FALSE, NULL);
    assert(job_entered && release_job && sync_done && id_done);
    vm_write64(0x1400, 0x1800);
    vm_write16(0x1408, 1);
    vm_write32(0x1600, 0xA5A5A5A5);
    HANDLE producer = CreateThread(NULL, 0, submit, NULL, 0, NULL);
    assert(producer && WaitForSingleObject(job_entered, 1000) == WAIT_OBJECT_0);
    HANDLE waiter = CreateThread(NULL, 0, sync_port, NULL, 0, NULL);
    assert(waiter && WaitForSingleObject(sync_done, 50) == WAIT_TIMEOUT);
    HANDLE id_waiter = CreateThread(NULL,0,wait_id,NULL,0,NULL);
    assert(id_waiter && WaitForSingleObject(id_done,50)==WAIT_TIMEOUT);
    jq_lock();
    const int targeted = jq_targeted_wake_enabled();
    jq_unlock();
    if (targeted) {
        unsigned count = 0;
        for (unsigned tries=0; tries<1000; ++tries) {
            jq_lock();
            count=0;
            for (JqCompletionWaiter* w=s_jq_targeted_waiters[0];w;w=w->next) ++count;
            if (count==2) {
                /* Unrelated queue/tag, future serial, and an incomplete
                 * matching predicate must not signal either waiter. */
                assert(!jq_notify_targeted(1,1,7,1));
                assert(!jq_notify_targeted(0,2,9,1));
                assert(!jq_notify_targeted(0,2,7,2));
                assert(!jq_notify_targeted(0,1,7,1));
            }
            jq_unlock();
            if (count==2) break;
            Sleep(1);
        }
        assert(count==2);
    }
    SetEvent(release_job);
    assert(WaitForSingleObject(producer, 1000) == WAIT_OBJECT_0);
    assert(WaitForSingleObject(waiter, 1000) == WAIT_OBJECT_0);
    assert(WaitForSingleObject(id_waiter,1000)==WAIT_OBJECT_0);
    jq_lock();
    assert(!s_jq_targeted_waiters[0]);
    jq_unlock();
    assert(dispatch_calls == 1 && vm_read32(0x1600) == 0xA5A5A5A5);
    assert(s_queues[0].submitCount == 1 && s_queues[0].completeCount == 1);
    assert(cellSpursShutdownJobQueue()==0);
    CloseHandle(producer); CloseHandle(waiter); CloseHandle(id_waiter);
    CloseHandle(job_entered); CloseHandle(release_job); CloseHandle(sync_done); CloseHandle(id_done);
    puts("job queue sync: tag mask ABI, completion ordering, no extra job/writes PASS");
    return 0;
}


/* The fixture replaces execution, not JQ ownership or scheduling. */
int spu_workload_dispatch_job_snapshot_shared(const uint8_t* image, uint32_t size,
        uint32_t ea, uint32_t ds, const uint8_t* desc,
        struct spu_immutable_fingerprint* fingerprint)
{
    assert(fingerprint);
    return spu_workload_dispatch_job_snapshot(image, size, ea, ds, desc);
}


/* Descriptor-copy specialization uses the fixture's original guest allocator. */
int32_t ps3_guest_memory_alloc_descriptor(const void* bytes, uint32_t size,
        uint32_t* ea, uint32_t* hint)
{
    int32_t rc = ps3_guest_memory_alloc(size, 128u, ea);
    *hint = 0;
    if (rc == 0 && *ea) {
        memcpy(vm_base + *ea, bytes, size);
        *hint = 1;
    }
    return rc;
}
int32_t ps3_guest_memory_free_descriptor(uint32_t ea, uint32_t hint)
{
    assert(hint == 1);
    return ps3_guest_memory_free(ea);
}
