/* Include in the Windows backend after d3d12_compile_request and compiler
 * helpers. A persistent, bounded, single speculative compiler. The renderer
 * owns disk/PSO cache publication. Never wait for speculative compilation
 * in a frame: exact ready results are taken; demanded unfinished work
 * uses the original on-demand compiler. A duplicate compile is possible.
 * Shutdown is the sole worker join. No guest pointers cross the boundary. */
#ifndef PS3_RSX_FP_COMPILE_POOL_H
#define PS3_RSX_FP_COMPILE_POOL_H
#define FP_POOL_LIMIT 8u
enum { FP_POOL_FREE, FP_POOL_QUEUED, FP_POOL_RUNNING, FP_POOL_READY };
typedef struct {
    d3d12_compile_request req;
    unsigned state;
    uint64_t serial;
} FPCompileSlot;
static struct {
    SRWLOCK lock;
    CONDITION_VARIABLE wake;
    HANDLE thread;
    int stop;
    uint64_t next_serial;
    FPCompileSlot slots[FP_POOL_LIMIT];
} s_fp_pool={SRWLOCK_INIT,CONDITION_VARIABLE_INIT};

static int d3d12_fp_pool_enabled(void)
{
    static int mode=-1;
    if(mode<0){
        const char* e=getenv("RSX_D3D12_FP_PERSISTENT_POOL");
        mode=e&&!strcmp(e,"1");
    }
    return mode;
}
static int d3d12_fp_pool_match(const FPCompileSlot* s,const char* source,size_t size)
{
    return s->state!=FP_POOL_FREE&&s->req.size==size&&s->req.source&&
           !memcmp(s->req.source,source,size);
}
/* Renderer-only speculative lookup. A positive match is only a hint:
 * a budget denial or later eviction may remove it before demand. The
 * exact demand path remains authoritative and never waits for compilation. */
static int d3d12_fp_pool_contains(const char* source,size_t size)
{
    if(!s_fp_pool.thread||!TryAcquireSRWLockShared(&s_fp_pool.lock))return 0;
    int found=0;
    if(!s_fp_pool.stop){
        for(unsigned i=0;i<FP_POOL_LIMIT;i++){
            if(d3d12_fp_pool_match(&s_fp_pool.slots[i],source,size)){
                found=1;break;
            }
        }
    }
    ReleaseSRWLockShared(&s_fp_pool.lock);
    return found;
}
static void d3d12_fp_pool_dispose(d3d12_compile_request* r)
{
    if(r->blob)r->blob->lpVtbl->Release(r->blob);
    if(r->errors)r->errors->lpVtbl->Release(r->errors);
    free((void*)r->source);
    memset(r,0,sizeof(*r));
}
static DWORD WINAPI d3d12_fp_pool_main(LPVOID unused)
{
    (void)unused;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    ps3_host_sched_apply("SHADER",-1);
    for(;;){
        AcquireSRWLockExclusive(&s_fp_pool.lock);
        FPCompileSlot* s=NULL;
        while(!s_fp_pool.stop){
            for(unsigned i=0;i<FP_POOL_LIMIT;i++){
                FPCompileSlot* p=&s_fp_pool.slots[i];
                if(p->state==FP_POOL_QUEUED&&(!s||p->serial<s->serial))s=p;
            }
            if(s)break;
            if(!SleepConditionVariableSRW(&s_fp_pool.wake,&s_fp_pool.lock,INFINITE,0)){
                s_fp_pool.stop=1;break;
            }
        }
        if(s_fp_pool.stop){ReleaseSRWLockExclusive(&s_fp_pool.lock);break;}
        s->state=FP_POOL_RUNNING;
        ReleaseSRWLockExclusive(&s_fp_pool.lock);
        /* No token wait: a speculative task must not compete for capacity
         * needed by required rendering. Denial discards the packet. */
        unsigned token=ps3_host_budget_take(1);
        if(token){
            d3d12_compile_worker(&s->req);
            ps3_host_budget_release(token);
            AcquireSRWLockExclusive(&s_fp_pool.lock);
            s->state=FP_POOL_READY;
            ReleaseSRWLockExclusive(&s_fp_pool.lock);
        }else{
            /* Budget denial is not a compile failure. Free the slot so a
             * later prepass can retry when capacity returns. Detach under
             * lock; release the source outside it. */
            AcquireSRWLockExclusive(&s_fp_pool.lock);
            d3d12_compile_request retired=s->req;
            memset(s,0,sizeof(*s));
            ReleaseSRWLockExclusive(&s_fp_pool.lock);
            d3d12_fp_pool_dispose(&retired);
        }
    }
    return 0;
}
/* Called only by renderer owner. No allocation or COM Release under lock.
 * Take ownership of the warm list's immutable source if accepted. */
static void d3d12_fp_pool_offer(d3d12_compile_request* r)
{
    if(!r->source||!d3d12_fp_pool_enabled())return;
    if(!s_fp_pool.thread){
        s_fp_pool.stop=0;
        s_fp_pool.thread=CreateThread(NULL,0,d3d12_fp_pool_main,NULL,0,NULL);
        if(!s_fp_pool.thread)return;
    }
    d3d12_compile_request retired={0};
    AcquireSRWLockExclusive(&s_fp_pool.lock);
    if(s_fp_pool.stop){ReleaseSRWLockExclusive(&s_fp_pool.lock);return;}
    FPCompileSlot* candidate=NULL;
    for(unsigned i=0;i<FP_POOL_LIMIT;i++){
        FPCompileSlot* p=&s_fp_pool.slots[i];
        if(d3d12_fp_pool_match(p,r->source,r->size)){
            ReleaseSRWLockExclusive(&s_fp_pool.lock);return;
        }
        /* Remember the first free slot but still check every later slot. */
        if(!candidate&&p->state==FP_POOL_FREE)candidate=p;
    }
    if(!candidate){
        for(unsigned i=0;i<FP_POOL_LIMIT;i++){
            FPCompileSlot* p=&s_fp_pool.slots[i];
            if(p->state==FP_POOL_RUNNING)continue;
            if(!candidate||p->serial<candidate->serial)candidate=p;
        }
    }
    if(candidate){
        retired=candidate->req;
        candidate->req=*r;memset(r,0,sizeof(*r));
        candidate->state=FP_POOL_QUEUED;
        candidate->serial=++s_fp_pool.next_serial;
        WakeConditionVariable(&s_fp_pool.wake);
    }
    ReleaseSRWLockExclusive(&s_fp_pool.lock);
    d3d12_fp_pool_dispose(&retired);
}
/* Return an exact completed blob, or cancel a queued duplicate and allow
 * immediate on-demand compilation. Never read a running request's outputs. */
static ID3DBlob* d3d12_fp_pool_take(const char* source,size_t size)
{
    if(!s_fp_pool.thread)return NULL;
    d3d12_compile_request r={0};
    AcquireSRWLockExclusive(&s_fp_pool.lock);
    for(unsigned i=0;i<FP_POOL_LIMIT;i++){
        FPCompileSlot* s=&s_fp_pool.slots[i];
        if(!d3d12_fp_pool_match(s,source,size))continue;
        if(s->state==FP_POOL_RUNNING)break;
        r=s->req;memset(s,0,sizeof(*s));
        break;
    }
    ReleaseSRWLockExclusive(&s_fp_pool.lock);
    ID3DBlob* blob=NULL;
    if(r.blob&&SUCCEEDED(r.hr)){
        blob=r.blob;r.blob=NULL;
        d3d12_shader_cache_write(r.source,r.size,r.name,"main",r.target,0,0,blob);
        ++s_perf_fp_warm_ready;++s_perf_fp_warm_used;
    }
    d3d12_fp_pool_dispose(&r);
    return blob;
}
static void d3d12_fp_pool_stop(void)
{
    if(!s_fp_pool.thread)return;
    AcquireSRWLockExclusive(&s_fp_pool.lock);
    s_fp_pool.stop=1;WakeAllConditionVariable(&s_fp_pool.wake);
    ReleaseSRWLockExclusive(&s_fp_pool.lock);
    if(WaitForSingleObject(s_fp_pool.thread,INFINITE)!=WAIT_OBJECT_0)
        d3d12_sync_stop("shader worker shutdown",0,E_FAIL);
    CloseHandle(s_fp_pool.thread);s_fp_pool.thread=NULL;
    for(unsigned i=0;i<FP_POOL_LIMIT;i++){
        d3d12_fp_pool_dispose(&s_fp_pool.slots[i].req);
        s_fp_pool.slots[i].state=FP_POOL_FREE;
    }
    s_fp_pool.next_serial=0;s_fp_pool.stop=0;
}
#endif
