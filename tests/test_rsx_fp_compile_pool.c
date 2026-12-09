/* POSIX host fixture for the production pool header. Models Windows lock,
 * thread and blob ownership with pthreads; not a Windows/D3D12 test.
 * clang -std=c17 -pthread -fsanitize=address,undefined -g \
 *   tests/test_rsx_fp_compile_pool.c -o /tmp/test_fp_pool && /tmp/test_fp_pool
 */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef pthread_mutex_t SRWLOCK;
typedef pthread_cond_t CONDITION_VARIABLE;
typedef unsigned long DWORD;
typedef void* LPVOID;
typedef pthread_t* HANDLE;
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define CONDITION_VARIABLE_INIT PTHREAD_COND_INITIALIZER
#define WINAPI
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define INFINITE (~0ul)
#define WAIT_OBJECT_0 0ul
#define E_FAIL (-1)
#define SUCCEEDED(hr) ((hr)>=0)
static void AcquireSRWLockExclusive(SRWLOCK* p){assert(!pthread_mutex_lock(p));}
static void ReleaseSRWLockExclusive(SRWLOCK* p){assert(!pthread_mutex_unlock(p));}
static int TryAcquireSRWLockShared(SRWLOCK* p){return !pthread_mutex_trylock(p);}
static void ReleaseSRWLockShared(SRWLOCK* p){ReleaseSRWLockExclusive(p);}
static void WakeConditionVariable(CONDITION_VARIABLE* p){assert(!pthread_cond_signal(p));}
static void WakeAllConditionVariable(CONDITION_VARIABLE* p){assert(!pthread_cond_broadcast(p));}
static int SleepConditionVariableSRW(CONDITION_VARIABLE* c,SRWLOCK* l,DWORD ms,unsigned flags)
{assert(ms==INFINITE&&!flags);return !pthread_cond_wait(c,l);}
static HANDLE GetCurrentThread(void){return NULL;}
static void SetThreadPriority(HANDLE h,int p){(void)h;(void)p;}
typedef struct {DWORD (*fn)(LPVOID);LPVOID arg;} ThreadStart;
static void* run_thread(void* v){ThreadStart s=*(ThreadStart*)v;free(v);s.fn(s.arg);return NULL;}
static HANDLE CreateThread(void* a,size_t b,DWORD (*fn)(LPVOID),LPVOID arg,DWORD f,DWORD* id)
{
    (void)a;(void)b;(void)f;(void)id;
    HANDLE h=malloc(sizeof(*h));ThreadStart* s=malloc(sizeof(*s));
    assert(h&&s);*s=(ThreadStart){fn,arg};assert(!pthread_create(h,NULL,run_thread,s));return h;
}
static DWORD WaitForSingleObject(HANDLE h,DWORD ms){assert(ms==INFINITE);return pthread_join(*h,NULL)?1:WAIT_OBJECT_0;}
static void CloseHandle(HANDLE h){free(h);}
static void d3d12_sync_stop(const char* s,uint64_t v,int e){(void)s;(void)v;(void)e;abort();}
static void ps3_host_sched_apply(const char* role,int idx){(void)role;(void)idx;}
static atomic_uint permit,held,compiles,blocked,live_blobs;
static unsigned ps3_host_budget_take(unsigned n){assert(n==1);if(!atomic_load(&permit))return 0;assert(!atomic_exchange(&held,1));return 1;}
static void ps3_host_budget_release(unsigned n){assert(n==1&&atomic_exchange(&held,0)==1);}
static void tick(void){struct timespec ts={0,1000000};nanosleep(&ts,NULL);}
typedef struct ID3DBlob ID3DBlob;
typedef struct {void (*Release)(ID3DBlob*);} BlobVtbl;
struct ID3DBlob {const BlobVtbl* lpVtbl;};
static void blob_release(ID3DBlob* b){assert(atomic_fetch_sub(&live_blobs,1)>0);free(b);}
static const BlobVtbl vtbl={blob_release};
typedef struct {const char* source;size_t size;const char* name;const char* target;int hr;ID3DBlob* blob;ID3DBlob* errors;int miss;} d3d12_compile_request;
static DWORD d3d12_compile_worker(LPVOID v)
{
    d3d12_compile_request* r=v;atomic_fetch_add(&compiles,1);
    while(atomic_load(&blocked))tick();
    r->blob=malloc(sizeof(*r->blob));assert(r->blob);r->blob->lpVtbl=&vtbl;
    atomic_fetch_add(&live_blobs,1);r->hr=0;return 0;
}
static unsigned s_perf_fp_warm_ready,s_perf_fp_warm_used,cache_writes;
static pthread_t owner;
static void d3d12_shader_cache_write(const char* s,size_t n,const char* name,const char* entry,const char* target,unsigned a,unsigned b,ID3DBlob* blob)
{
    assert(pthread_equal(owner,pthread_self()));assert(s&&n&&name&&entry&&target&&!a&&!b&&blob);++cache_writes;
}
#include "../libs/video/rsx_fp_compile_pool.h"
static d3d12_compile_request request(const char* s)
{
    d3d12_compile_request r={0};r.source=strdup(s);assert(r.source);
    r.size=strlen(s);r.name="guest_fp";r.target="ps_5_0";return r;
}
static unsigned state(const char* s)
{
    unsigned result=FP_POOL_FREE;
    AcquireSRWLockExclusive(&s_fp_pool.lock);
    for(unsigned i=0;i<FP_POOL_LIMIT;i++)if(d3d12_fp_pool_match(&s_fp_pool.slots[i],s,strlen(s))){result=s_fp_pool.slots[i].state;break;}
    ReleaseSRWLockExclusive(&s_fp_pool.lock);return result;
}
static void wait_state(const char* s,unsigned wanted)
{
    for(unsigned i=0;i<5000;i++){if(state(s)==wanted)return;tick();}
    fprintf(stderr,"timeout for %s state %u\n",s,wanted);abort();
}
static int contains(const char* s)
{
    for(unsigned i=0;i<5000;i++){if(d3d12_fp_pool_contains(s,strlen(s)))return 1;tick();}
    return 0;
}
int main(void)
{
    owner=pthread_self();assert(!setenv("RSX_D3D12_FP_PERSISTENT_POOL","1",1));
    /* Denial releases ownership and permits the same exact packet to retry. */
    for(unsigned i=0;i<100;i++){
        atomic_store(&permit,0);d3d12_compile_request r=request("retry");
        d3d12_fp_pool_offer(&r);assert(!r.source);wait_state("retry",FP_POOL_FREE);
        assert(atomic_load(&compiles)==i);
        atomic_store(&permit,1);r=request("retry");d3d12_fp_pool_offer(&r);assert(!r.source);
        wait_state("retry",FP_POOL_READY);assert(contains("retry"));
        ID3DBlob* b=d3d12_fp_pool_take("retry",5);assert(b);b->lpVtbl->Release(b);
        assert(state("retry")==FP_POOL_FREE);
    }
    /* Running results cannot be stolen. Queued duplicates do not consume
     * ownership, even with a free slot before the matching slot. */
    atomic_store(&blocked,1);d3d12_compile_request r=request("running");
    d3d12_fp_pool_offer(&r);wait_state("running",FP_POOL_RUNNING);assert(contains("running"));
    assert(!d3d12_fp_pool_take("running",7));assert(state("running")==FP_POOL_RUNNING);
    r=request("first");d3d12_fp_pool_offer(&r);r=request("second");d3d12_fp_pool_offer(&r);
    assert(!d3d12_fp_pool_take("first",5));assert(state("first")==FP_POOL_FREE);
    assert(contains("second"));r=request("second");d3d12_fp_pool_offer(&r);assert(r.source);d3d12_fp_pool_dispose(&r);
    assert(!d3d12_fp_pool_take("second",6));assert(state("second")==FP_POOL_FREE);
    atomic_store(&blocked,0);wait_state("running",FP_POOL_READY);
    ID3DBlob* b=d3d12_fp_pool_take("running",7);assert(b);b->lpVtbl->Release(b);
    assert(cache_writes==101&&s_perf_fp_warm_used==101&&s_perf_fp_warm_ready==101);
    assert(atomic_load(&compiles)==101&&!atomic_load(&held));
    /* Shutdown disposes unused completed results and frees the thread. */
    r=request("unused");d3d12_fp_pool_offer(&r);wait_state("unused",FP_POOL_READY);
    d3d12_fp_pool_stop();assert(!s_fp_pool.thread&&!atomic_load(&live_blobs));
    for(unsigned i=0;i<FP_POOL_LIMIT;i++)assert(s_fp_pool.slots[i].state==FP_POOL_FREE);
    puts("PASS: 100 denial/retry cycles, running/queued demand, duplicate ownership, shutdown");return 0;
}
