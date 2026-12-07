/* Exercise actual flag syscalls, not a model of their predicates. */
#define PS3_SYNC_TEST_HOOKS 1
#include "../sys_event.c"
#include <stdio.h>
#include <stdlib.h>

/* Symbols sys_event.c references that this test never reaches. */
uint8_t* vm_base;
uint32_t g_spu_pending_evt[3];
int g_spu_pending_evt_valid;
void ppu_dump_guest_stack(ppu_context* c, const char* w) { (void)c; (void)w; }
int spu_dispatch_frame_by_queue(uint32_t a, uint32_t b) { (void)a; (void)b; return 0; }
size_t spu_elf_image_size(const uint8_t* i, size_t m) { (void)i; (void)m; return 0; }
int spu_workload_dispatch_async(const uint8_t* i, uint32_t s, uint32_t e) { (void)i; (void)s; (void)e; return 0; }
void ydkj_release_pending_threads(void) {}
void ppu_thread_note_block(uint64_t tid) { (void)tid; }
#ifdef _WIN32
/* sys_timer.c provides these on Windows (inline elsewhere); the timed waits are never reached. */
int64_t lv2_usec_deadline(uint64_t usec) { (void)usec; return 0; }
int lv2_deadline_passed(int64_t deadline) { (void)deadline; return 1; }
#endif


#include <assert.h>
typedef struct { uint32_t id,mode; uint64_t bits,timeout; int done; int64_t rc; } Wait;
#ifdef _WIN32
static DWORD WINAPI run_wait(LPVOID arg)
#else
static void* run_wait(void* arg)
#endif
{
    Wait* w=(Wait*)arg;
    ppu_context c; memset(&c,0,sizeof c);
    c.gpr[3]=w->id; c.gpr[4]=w->bits; c.gpr[5]=w->mode; c.gpr[7]=w->timeout;
    w->rc=sys_event_flag_wait(&c);
    __atomic_store_n(&w->done,1,__ATOMIC_RELEASE);
    return 0;
}
static void yield_host(void) {
#ifdef _WIN32
    SwitchToThread();
#else
    sched_yield();
#endif
}
/* Park exactly one operation AFTER admission and BEFORE native lock
 * acquisition. Destroy must retire the slot and wait without retaining
 * the table lock, even if the admitted operation has not entered yet. */
static uint32_t hook_id;
static int hook_pause, hook_pinned, hook_retired, hook_release;
int ps3_sync_test_hook(const char* point,uint32_t id)
{
    if(id!=hook_id) return 0;
    if(!strcmp(point,"event_flag.operation.pinned")) {
        int expected=1;
        if(__atomic_compare_exchange_n(&hook_pause,&expected,0,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            __atomic_store_n(&hook_pinned,1,__ATOMIC_RELEASE);
            while(!__atomic_load_n(&hook_release,__ATOMIC_ACQUIRE)) yield_host();
        }
    } else if(!strcmp(point,"event_flag.destroy.inactive")) {
        __atomic_store_n(&hook_retired,1,__ATOMIC_RELEASE);
    }
    return 0;
}
static void wait_hook(int* state) {
    while(!__atomic_load_n(state,__ATOMIC_ACQUIRE)) yield_host();
}

static void wait_count(uint32_t id,unsigned n) {
    for(;;) {
        sys_event_flag_info* f=flag_lock_live(id);
        assert(f);
        unsigned count=f->waiters;
        flag_unlock(f);
        if(count==n)return;
        yield_host();
    }
}
static int64_t call(int64_t (*fn)(ppu_context*),uint32_t id,uint64_t bits) {
    ppu_context c; memset(&c,0,sizeof c); c.gpr[3]=id; c.gpr[4]=bits; return fn(&c);
}
typedef struct {
    int64_t (*fn)(ppu_context*);
    uint32_t id;
    uint64_t bits;
    int done;
    int64_t rc;
} FlagOperation;
#ifdef _WIN32
static DWORD WINAPI run_flag_operation(LPVOID opaque)
#else
static void* run_flag_operation(void* opaque)
#endif
{
    FlagOperation* op=(FlagOperation*)opaque;
    op->rc=call(op->fn,op->id,op->bits);
    __atomic_store_n(&op->done,1,__ATOMIC_RELEASE);
    return 0;
}
static uint32_t read_id(const uint8_t* memory,uint32_t offset)
{
    const uint8_t* p=memory+offset;
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static void test_pinned_retirement(uint8_t* memory)
{
    assert(sys_event_flag_create_host(0x100,0)==CELL_OK);
    const uint32_t id=read_id(memory,0x100);
    hook_id=id;
    hook_pinned=hook_retired=hook_release=0;
    __atomic_store_n(&hook_pause,1,__ATOMIC_RELEASE);
    FlagOperation set={sys_event_flag_set,id,0x80,0,0};
    FlagOperation destroy={sys_event_flag_destroy,id,0,0,0};
#ifdef _WIN32
    HANDLE setter=CreateThread(NULL,0,run_flag_operation,&set,0,NULL);
    assert(setter);
#else
    pthread_t setter;
    assert(!pthread_create(&setter,NULL,run_flag_operation,&set));
#endif
    wait_hook(&hook_pinned);
#ifdef _WIN32
    HANDLE destroyer=CreateThread(NULL,0,run_flag_operation,&destroy,0,NULL);
    assert(destroyer);
#else
    pthread_t destroyer;
    assert(!pthread_create(&destroyer,NULL,run_flag_operation,&destroy));
#endif
    wait_hook(&hook_retired);
    assert(!__atomic_load_n(&destroy.done,__ATOMIC_ACQUIRE));
    assert(!__atomic_load_n(&set.done,__ATOMIC_ACQUIRE));
    assert((uint32_t)call(sys_event_flag_set,id,1)==CELL_ESRCH);
    /* A different slot can be created and used while the old operation
     * is pinned; the retiring ID cannot be recycled yet. */
    assert(sys_event_flag_create_host(0x104,4)==CELL_OK);
    const uint32_t other=read_id(memory,0x104);
    assert(other!=id);
    assert(call(sys_event_flag_set,other,2)==CELL_OK);
    assert(call(sys_event_flag_get,other,0x200)==CELL_OK && memory[0x207]==6);
    assert(call(sys_event_flag_destroy,other,0)==CELL_OK);
    __atomic_store_n(&hook_release,1,__ATOMIC_RELEASE);
#ifdef _WIN32
    assert(WaitForSingleObject(setter,5000)==WAIT_OBJECT_0);
    assert(WaitForSingleObject(destroyer,5000)==WAIT_OBJECT_0);
    CloseHandle(setter); CloseHandle(destroyer);
#else
    assert(!pthread_join(setter,NULL));
    assert(!pthread_join(destroyer,NULL));
#endif
    assert((uint32_t)set.rc==CELL_ESRCH && destroy.rc==CELL_OK);
    assert(!__atomic_load_n(&s_evt_flag_pins[id-1],__ATOMIC_ACQUIRE));
    assert(!s_evt_flag_retiring[id-1]);
    assert(sys_event_flag_create_host(0x100,0x20)==CELL_OK);
    assert(read_id(memory,0x100)==id);
    assert(call(sys_event_flag_get,id,0x200)==CELL_OK && memory[0x207]==0x20);
    assert(call(sys_event_flag_destroy,id,0)==CELL_OK);
    hook_id=0;
    puts("event flag pinned operation / retirement / reuse passed");
}
int main(void) {
    static uint8_t memory[65536];
    vm_base=memory;
    assert(sys_event_flag_create_host(0x100,0)==CELL_OK);
    uint32_t id=((uint32_t)memory[0x100]<<24)|((uint32_t)memory[0x101]<<16)|
                ((uint32_t)memory[0x102]<<8)|memory[0x103];
    Wait w[]={{id,SYS_EVENT_FLAG_WAIT_AND|SYS_EVENT_FLAG_WAIT_CLEAR,3,0,0,0},
              {id,SYS_EVENT_FLAG_WAIT_OR,4,0,0,0},
              {id,SYS_EVENT_FLAG_WAIT_OR,4,0,0,0},
              {id,SYS_EVENT_FLAG_WAIT_OR,8,0,0,0}};
#ifdef _WIN32
    HANDLE th[4];
    for(unsigned i=0;i<4;i++) { th[i]=CreateThread(NULL,0,run_wait,&w[i],0,NULL); assert(th[i]); }
#else
    pthread_t th[4];
    for(unsigned i=0;i<4;i++) assert(!pthread_create(&th[i],NULL,run_wait,&w[i]));
#endif
    wait_count(id,4);
#if defined(PS3RECOMP_OPTIMIZE) && PS3RECOMP_OPTIMIZE
    sys_event_flag_info* f=flag_lock_live(id);
    assert(f->target_waiters && !f->shared_waiters);
    flag_unlock(f);
#endif
    assert((uint32_t)call(sys_event_flag_destroy,id,0)==CELL_EBUSY);
    assert(call(sys_event_flag_set,id,1)==CELL_OK);
    wait_count(id,4);
    assert(call(sys_event_flag_set,id,4)==CELL_OK);
    wait_count(id,2);
    assert(call(sys_event_flag_set,id,2)==CELL_OK);
    wait_count(id,1);
    assert(call(sys_event_flag_cancel,id,0)==CELL_OK);
#ifdef _WIN32
    WaitForMultipleObjects(4,th,TRUE,INFINITE);
    for(unsigned i=0;i<4;i++) CloseHandle(th[i]);
#else
    for(unsigned i=0;i<4;i++) pthread_join(th[i],NULL);
#endif
    assert(w[0].rc==CELL_OK && w[1].rc==CELL_OK && w[2].rc==CELL_OK);
    assert((uint32_t)w[3].rc==CELL_ECANCELED);
    /* Clear-on-wait removed 1 and 2, but the two non-clearing waiters left 4. */
    assert(call(sys_event_flag_get,id,0x200)==CELL_OK && memory[0x207]==4);
    Wait timeout={id,SYS_EVENT_FLAG_WAIT_OR,16,10000,0,0};
    run_wait(&timeout);
    assert((uint32_t)timeout.rc==CELL_ETIMEDOUT);
    wait_count(id,0);
    assert(call(sys_event_flag_destroy,id,0)==CELL_OK);
    /* A retired slot must be reusable only after admitted operations leave. */
    assert(!__atomic_load_n(&s_evt_flag_pins[id-1],__ATOMIC_ACQUIRE));
    assert(!s_evt_flag_retiring[id-1]);
    assert(sys_event_flag_create_host(0x100,0)==CELL_OK);
    assert(call(sys_event_flag_destroy,id,0)==CELL_OK);
    test_pinned_retirement(memory);
    puts("event flag targeted predicates, clear, cancel, timeout and destroy passed");
    return 0;
}
