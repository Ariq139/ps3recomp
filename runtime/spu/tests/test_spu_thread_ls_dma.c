/* MFC transfers to the SPU thread local-store window (0xF0000000 +
 * spu_num * 0x100000): a GET or PUT there moves data between local stores,
 * not guest memory. Resistance 3's collision job gathers records out of a
 * local store this way, and reading guest memory instead gave it zeros. */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint8_t guest_memory[1u << 20];
uint8_t* vm_base = guest_memory;
uint32_t ppu_vm_size = 0;

/* The unit under test. */
#include "../spu_channels.c"
#include "../spu_workload.h"

static int g_pass, g_fail;

static void check(int ok, const char* what)
{
    if (ok) { g_pass++; return; }
    g_fail++;
    printf("  FAIL: %s\n", what);
}

#define CHECK(cond)  check((cond), #cond)

#define SPURS_EA    0x00080000u
#define PEER_LSA    0x7400u
#define LOCAL_LSA   0x22340u
#define PUT_LSA     0x8000u

static const uint8_t k_pm[16];          /* a policy module only needs bytes to load */
static const uint8_t k_spu0[16] = { 0xA0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
static const uint8_t k_spu1[16] = { 0xB1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
static spu_context* g_spu0;
static spu_context* g_other;
static int g_rc_peer_get, g_rc_self_get, g_rc_put;
static uint8_t g_got_peer[16], g_got_self[16];

/* SPU 0: leaves a record in its own local store. */
static void spu0_entry(spu_context* ctx)
{
    g_spu0 = ctx;
    memcpy(&ctx->ls[PEER_LSA], k_spu0, sizeof k_spu0);
}

/* SPU 0 of a second workload of the same instance. */
static void other_entry(spu_context* ctx) { g_other = ctx; }

/* SPU 1: reads SPU 0's record and its own through the window, writes one into SPU 0. */
static void spu1_entry(spu_context* ctx)
{
    memcpy(&ctx->ls[PEER_LSA], k_spu1, sizeof k_spu1);
    g_rc_peer_get = mfc_do_transfer(ctx, LOCAL_LSA, 0xF0000000u + PEER_LSA, 16, MFC_GET_CMD);
    memcpy(g_got_peer, &ctx->ls[LOCAL_LSA], 16);
    g_rc_self_get = mfc_do_transfer(ctx, LOCAL_LSA, 0xF0100000u + PEER_LSA, 16, MFC_GET_CMD);
    memcpy(g_got_self, &ctx->ls[LOCAL_LSA], 16);
    g_rc_put = mfc_do_transfer(ctx, PEER_LSA, 0xF0000000u + PUT_LSA, 16, MFC_PUT_CMD);
}

/* ---------------------------------------------------------------------------
 * Link stubs: PPU memory hooks, diagnostics and title-specific SPURS hooks.
 * None of them is on the path this test drives.
 * -----------------------------------------------------------------------*/
void ppu_resv_break_store(uint64_t ea)                 { (void)ea; }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w)
{
    (void)a; (void)v; (void)w;
}
unsigned long long ps3_ms_now(void)                    { return 0; }
uint32_t g_ww_lo = 0xFFFFFFFFu, g_ww_hi = 0;
int      g_resv_store_active = 0;
uint32_t g_barrier_sync_watch = 0;

void (*g_spurs_kernel_hook)(uint32_t) = 0;
uint32_t g_ydkj_spurs_ctx_ea = 0;
uint32_t g_ydkj_real_spurs_ea = 0;
uint32_t g_ydkj_real_taskset_ea = 0;
uint32_t g_ydkj_real_taskid = 0;
void spurs_ef_set_from_spu(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; }
void ydkj_wake_all_event_flags(void)                   { }
void spurs_pm_build_context(spu_context* c, uint32_t a, uint32_t b, uint32_t d)
{
    (void)c; (void)a; (void)b; (void)d;
}
uint32_t g_spu_image_src_ea, g_spu_image_ls_start, g_spu_image_span;
void spu_thread_publish_ctx(uint32_t tid, void* ctx) { (void)tid; (void)ctx; }

int main(void)
{
    printf("SPU thread local-store DMA window\n");
    /* Actual coherence watch path: a write before park must not be lost;
     * disarming removes the callback before stack storage is reused. */
    CHECK(spu_dma_poll_range(0x10000,0x200,16,MFC_GET_CMD));
    CHECK(!spu_dma_poll_range(0x1007f,0x20f,2,MFC_GET_CMD));
    CHECK(!spu_dma_poll_range(0x10000,0x200,16,MFC_GETL_CMD));
    CHECK(!spu_dma_poll_range(0xf0000000,0x200,16,MFC_GET_CMD));
    CHECK(!spu_dma_poll_range(0x100000000ull,0x200,16,MFC_GET_CMD));
    CHECK(!spu_dma_poll_range(0x10000,0x40000,16,MFC_GET_CMD));
    spu_coh_watch watch;
    uint32_t fired=0,expected=0;
    spu_dma_poll_arm(&watch,0x10000,&fired);
    spu_lockline_lock();
    spu_coh_notify_write(0x10080);
    spu_lockline_unlock();
    CHECK(__atomic_load_n(&fired,__ATOMIC_ACQUIRE)==0);
    spu_lockline_lock();
    spu_coh_notify_write(0x10004);
    spu_lockline_unlock();
    CHECK(__atomic_load_n(&fired,__ATOMIC_ACQUIRE)==1);
    CHECK(WaitOnAddress(&fired,&expected,sizeof(fired),1));
    spu_dma_poll_disarm(&watch);
    __atomic_store_n(&fired,0,__ATOMIC_RELAXED);
    spu_lockline_lock();
    spu_coh_notify_write(0x10004);
    spu_lockline_unlock();
    CHECK(__atomic_load_n(&fired,__ATOMIC_ACQUIRE)==0);

    {
        static spu_context job;
        extern uint8_t g_vm_page_bitmap[65536/8];
        spu_context_init(&job,0);
        job.image_id=0x5009;
        job.spurs_job_services=1;
        g_vm_page_bitmap[0x10000u>>19] |= 1u << ((0x10000u>>16)&7u);
        for (unsigned i=0;i<64;++i) guest_memory[0x10100+i]=(uint8_t)(i*31u+7u);
        CHECK(mfc_do_transfer(&job,0x300,0x10100,64,MFC_GET_CMD)==0);
        CHECK(!memcmp(job.ls+0x300,guest_memory+0x10100,64));
        memset(job.ls+0x300,0x6a,64);
        CHECK(mfc_do_transfer(&job,0x300,0x10200,64,MFC_PUT_CMD)==0);
        CHECK(!memcmp(job.ls+0x300,guest_memory+0x10200,64));
        CHECK(!mfc_try_fast_transfer(&job,0x301,0x10100,64,MFC_GET_CMD));
        CHECK(!mfc_try_fast_transfer(&job,0x300,0xf0000000u,64,MFC_GET_CMD));
        CHECK(!mfc_try_fast_transfer(&job,0x300,0x10100,64,MFC_GETL_CMD));
        const char* fast=getenv("SPU_DMA_FAST_IMAGE");
        CHECK(mfc_try_fast_transfer(&job,0x300,0x10100,64,MFC_GET_CMD)==(fast && !strcmp(fast,"0x5009")));

        /* Three contiguous elements, preserving each original entry's size.
         * Compare the actual list dispatcher, not only the pure planner. */
        spu_ls_write32(&job,0x1000,16); spu_ls_write32(&job,0x1004,0x10100);
        spu_ls_write32(&job,0x1008,32); spu_ls_write32(&job,0x100c,0x10110);
        spu_ls_write32(&job,0x1010,16); spu_ls_write32(&job,0x1014,0x10130);
        uint32_t next=0;
        const char* list=getenv("SPU_DMA_LIST_RUNS");
        const int enabled=fast && !strcmp(fast,"0x5009") && (!list || !strcmp(list,"1"));
        CHECK(mfc_try_list_get_run(&job,0x1000,3,0x400,0,MFC_GET_CMD,&next)==(enabled?3u:0u));
        if (enabled) {
            CHECK(next==0x440);
            CHECK(!memcmp(job.ls+0x400,guest_memory+0x10100,64));
        }
        memset(job.ls+0x400,0,64);
        CHECK(mfc_run_list(&job,0x1000,3,0x400,0,MFC_GET_CMD,2)==0);
        CHECK(!memcmp(job.ls+0x400,guest_memory+0x10100,64));
        CHECK(!mfc_try_list_get_run(&job,0x1000,3,0x1000,0,MFC_GET_CMD,&next));
        CHECK(!mfc_try_list_get_run(&job,0x1000,3,0x400,0,MFC_PUT_CMD,&next));
        CHECK(!mfc_try_list_get_run(&job,0x1000,3,0x400,1ull<<32,MFC_GET_CMD,&next));
        /* Stalled list retains the parked cursor and reads edited descriptors
         * only after acknowledgement, on both scalar and run paths. */
        spu_ls_write32(&job,0x1010,0x80000010u);
        spu_ls_write32(&job,0x1018,16); spu_ls_write32(&job,0x101c,0x10100);
        memset(job.ls+0x500,0,80);
        CHECK(mfc_run_list(&job,0x1000,4,0x500,0,MFC_GET_CMD,2)==0);
        CHECK(job.list_stall_mask & (1u<<2));
        CHECK(job.list_stall_elem_lsa[2]==0x1018 && job.list_stall_remaining[2]==1);
        CHECK(job.list_stall_dest_lsa[2]==0x540);
        CHECK(!memcmp(job.ls+0x500,guest_memory+0x10100,64));
        spu_ls_write32(&job,0x101c,0x10120);
        mfc_engine list_engine;
        mfc_engine_init(&list_engine);
        CHECK(mfc_list_stall_ack(&list_engine,&job,2)==0);
        CHECK(!(job.list_stall_mask & (1u<<2)) && (list_engine.tag_completed & (1u<<2)));
        CHECK(!memcmp(job.ls+0x540,guest_memory+0x10120,16));
    }

    spu_run_policy_module(spu0_entry, 1, k_pm, sizeof k_pm, 0, 0, SPURS_EA, 0);
    spu_run_policy_module(spu1_entry, 1, k_pm, sizeof k_pm, 0, 0, SPURS_EA, 1);

    CHECK(g_spu0 != NULL);
    CHECK(g_rc_peer_get == 0);
    CHECK(memcmp(g_got_peer, k_spu0, 16) == 0);        /* SPU 0's local store, not guest memory */
    CHECK(g_rc_self_get == 0);
    CHECK(memcmp(g_got_self, k_spu1, 16) == 0);        /* its own SPU number reaches itself */
    CHECK(g_rc_put == 0);
    CHECK(g_spu0 && memcmp(&g_spu0->ls[PUT_LSA], k_spu1, 16) == 0);
    {   /* guest memory under the window is untouched */
        static const uint8_t zero[16];
        CHECK(memcmp(guest_memory + PEER_LSA, zero, 16) == 0);
    }

    {   /* Removing a workload frees its contexts: SPU 1's "entered last" context was one of them. */
        spu_run_policy_module(other_entry, 1, k_pm, sizeof k_pm, 0, 1, SPURS_EA, 0);
        CHECK(g_other != NULL && spu_thread_ls_peer(g_other, 1) != NULL);
        CHECK(spurs_policy_release_workload(SPURS_EA, 0) == 0);
        CHECK(spu_thread_ls_peer(g_other, 1) == NULL);           /* not the freed context */
        CHECK(spu_thread_ls_peer(g_other, 0) == g_other);        /* its own SPU still reaches itself */
    }

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
