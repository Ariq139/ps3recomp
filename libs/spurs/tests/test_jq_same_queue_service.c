/* Regression for the one-lane service bottleneck: the second independent
 * job in the SAME queue can finish while an older job occupies lane zero.
 * Exercise real admission, tag snapshots, barrier dispatch and shutdown;
 * replace only lifted job execution and guest allocation with a fixture. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include "../cellSpursJq.c"
#define PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS 1
#include "../../../p5_feb16/jq_worker_defaults.h"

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
int32_t ps3_guest_memory_alloc(uint32_t size, uint32_t align, uint32_t* out)
{ (void)size; (void)align; *out = 0; return -1; }
int32_t ps3_guest_memory_free(uint32_t ea) { (void)ea; return 0; }
int32_t ps3_guest_memory_alloc_descriptor(const void* bytes, uint32_t size,
                                          uint32_t* ea, uint32_t* hint)
{ (void)bytes; (void)size; *ea = *hint = 0; return -1; }
int32_t ps3_guest_memory_free_descriptor(uint32_t ea, uint32_t hint)
{ (void)ea; (void)hint; return 0; }
void spu_workload_job_cache_thread_cleanup(void) {}

static _Thread_local u32 lane;
static LONG lane_active[2], job_lane[4];
static HANDLE entered[4], release_job[3], sync_done;

void spurs_job_set_spu_num(uint32_t n) { assert(n < 2); lane = n; }

int spu_workload_dispatch_job_snapshot(const uint8_t* image, uint32_t size,
                                        uint32_t ea, uint32_t ds, const uint8_t* desc)
{
    assert(image && size == 16 && ds == 128 && desc);
    assert(ea >= 0x1400 && ea <= 0x1700 && !(ea & 0xff));
    unsigned i = (ea - 0x1400) / 0x100;
    assert(InterlockedCompareExchange(&lane_active[lane], 1, 0) == 0);
    InterlockedExchange(&job_lane[i], (LONG)lane);
    SetEvent(entered[i]);
    if (i < 3)
        assert(WaitForSingleObject(release_job[i], 10000) == WAIT_OBJECT_0);
    assert(InterlockedExchange(&lane_active[lane], 0) == 1);
    return 1;
}

int spu_workload_dispatch_job_snapshot_shared(const uint8_t* image, uint32_t size,
        uint32_t ea, uint32_t ds, const uint8_t* desc,
        struct spu_immutable_fingerprint* fingerprint)
{
    assert(fingerprint);
    return spu_workload_dispatch_job_snapshot(image, size, ea, ds, desc);
}

static DWORD WINAPI sync_tag(void* unused)
{
    (void)unused;
    assert(cellSpursJobQueuePort2PushSync(0x1200, (1u << 7) | (1u << 4), 0, 0, 0, 0, 0, 0) == CELL_OK);
    SetEvent(sync_done);
    return 0;
}

static void submit(unsigned i, u32 tag, u32 flags)
{
    assert(jq_push_slot_mode_flags(0, 0x1400 + i*0x100, 128, tag, 0, 0, flags) == CELL_OK);
}

int main(int argc, char** argv)
{
    const int single = argc > 1 && !strcmp(argv[1], "--single");
    const int exclusive = argc > 1 && !strcmp(argv[1], "--exclusive");
    assert(_putenv_s("SPURS_JQ_WORKERS", single ? "1" : "") == 0);
    p5_feb16_set_jq_worker_default();
    assert(jq_requested_workers() == (single ? 1 : 2));
    assert(_putenv_s("SPURS_JQ_SHARE_IMAGES", "1") == 0);

    for (unsigned i = 0; i < 4; ++i) {
        entered[i] = CreateEvent(NULL, TRUE, FALSE, NULL);
        assert(entered[i]);
        if (i < 3) {
            release_job[i] = CreateEvent(NULL, TRUE, FALSE, NULL);
            assert(release_job[i]);
        }
        vm_write64(0x1400+i*0x100, 0x2000);
        vm_write16(0x1408+i*0x100, 1);
    }
    sync_done = CreateEvent(NULL, TRUE, FALSE, NULL);
    assert(sync_done);
    assert(jq_create_state(0x1000, 4) == 0);
    assert(jq_register_port(0x1200, 0) == CELL_OK);
    submit(0, 3, 0);
    assert(WaitForSingleObject(entered[0], 3000) == WAIT_OBJECT_0);
    submit(1, 7, 0);
    if (single) {
        assert(WaitForSingleObject(entered[1], 100) == WAIT_TIMEOUT);
    } else {
        assert(WaitForSingleObject(entered[1], 3000) == WAIT_OBJECT_0);
        assert(InterlockedCompareExchange(&job_lane[0], 0, 0) !=
               InterlockedCompareExchange(&job_lane[1], 0, 0));
    }

    HANDLE waiter = CreateThread(NULL, 0, sync_tag, NULL, 0, NULL);
    assert(waiter);
    /* Observe the actual completion waiter under the pool lock, after it
     * captured tag 7 and initially empty tag 4. Neither later admission
     * may extend this snapshot. */
    int snapshot_taken = 0;
    for (unsigned i = 0; i < 3000 && !snapshot_taken; ++i) {
        jq_lock();
        snapshot_taken = s_jq_completion_waiters != 0;
        jq_unlock();
        if (!snapshot_taken) Sleep(1);
    }
    assert(snapshot_taken);
    submit(2, 7, exclusive ? JQ_FLAG_EXCLUSIVE_JOB : JQ_FLAG_SYNC_JOB);
    submit(3, 4, 0);
    assert(WaitForSingleObject(sync_done, 30) == WAIT_TIMEOUT);
    assert(WaitForSingleObject(entered[2], 30) == WAIT_TIMEOUT);
    assert(WaitForSingleObject(entered[3], 30) == WAIT_TIMEOUT);

    if (single) {
        SetEvent(release_job[0]);
        assert(WaitForSingleObject(entered[1], 3000) == WAIT_OBJECT_0);
    }
    SetEvent(release_job[1]);
    assert(WaitForSingleObject(sync_done, 3000) == WAIT_OBJECT_0);
    assert(WaitForSingleObject(waiter, 3000) == WAIT_OBJECT_0);
    if (!single) {
        /* The target completed without waiting for the older unrelated
         * job. The later barrier still cannot pass that older job. */
        assert(WaitForSingleObject(entered[2], 100) == WAIT_TIMEOUT);
        assert(WaitForSingleObject(entered[3], 30) == WAIT_TIMEOUT);
        SetEvent(release_job[0]);
    }

    assert(WaitForSingleObject(entered[2], 3000) == WAIT_OBJECT_0);
    assert(WaitForSingleObject(entered[3], 100) == WAIT_TIMEOUT);
    SetEvent(release_job[2]);
    assert(WaitForSingleObject(entered[3], 3000) == WAIT_OBJECT_0);
    assert(cellSpursShutdownJobQueue() == CELL_OK);
    assert(s_queues[0].jobCount == 0 && s_queues[0].completeCount == 4);
    for (u32 id = 1; id <= 4; ++id)
        assert(jq_status_for_id(&s_queues[0], id) == CELL_OK);
    assert(!lane_active[0] && !lane_active[1]);
    CloseHandle(waiter);
    CloseHandle(sync_done);
    for (unsigned i = 0; i < 4; ++i) {
        CloseHandle(entered[i]);
        if (i < 3) CloseHandle(release_job[i]);
    }
    puts(single ? "single-lane baseline: independent target waits behind older job" :
                  "two-lane service: independent target progresses; barriers and snapshots hold");
    return 0;
}
