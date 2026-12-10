#ifndef PS3RECOMP_SPU_JOB_CONTEXT_CACHE_H
#define PS3RECOMP_SPU_JOB_CONTEXT_CACHE_H
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#ifdef _WIN32
#include "../../include/ps3emu/ps3_opt_env.h"
#include <windows.h>
static DWORD s_job_context_key = FLS_OUT_OF_INDEXES;
static INIT_ONCE s_job_context_once = INIT_ONCE_STATIC_INIT;
/* Keep allocation metadata out of the architectural context. The same
 * ownership header is used by both ordinary and write-watch allocations. */
#define JOB_CONTEXT_PREFIX 64u
typedef struct {
 size_t bytes;
 unsigned virtual_alloc, tracking;
} job_context_alloc;
static int job_context_watch_enabled(void)
{
 static int mode=-1;
 int on=__atomic_load_n(&mode,__ATOMIC_ACQUIRE);
 if(on<0) {
  const char* e=ps3_opt_env("SPU_JOB_RESET_WRITE_WATCH");
  on=e && !strcmp(e,"1");
  __atomic_store_n(&mode,on,__ATOMIC_RELEASE);
 }
 return on;
}
static job_context_alloc* job_context_header(void* p)
{
 return (job_context_alloc*)((unsigned char*)p-JOB_CONTEXT_PREFIX);
}
static VOID CALLBACK job_context_destroy(void* p)
{
 if(!p)return;
 job_context_alloc* a=job_context_header(p);
 if(a->virtual_alloc)VirtualFree(a,0,MEM_RELEASE);
 else free(a);
}
static void* job_context_new(size_t bytes)
{
 if(bytes>SIZE_MAX-JOB_CONTEXT_PREFIX)return NULL;
 job_context_alloc* a=NULL;
 if(job_context_watch_enabled())
  a=(job_context_alloc*)VirtualAlloc(NULL,bytes+JOB_CONTEXT_PREFIX,
                       MEM_RESERVE|MEM_COMMIT|MEM_WRITE_WATCH,PAGE_READWRITE);
 const int watched=a!=NULL;
 if(!a)a=(job_context_alloc*)malloc(bytes+JOB_CONTEXT_PREFIX);
 if(!a)return NULL;
 a->bytes=bytes;a->virtual_alloc=watched;a->tracking=watched;
 return (unsigned char*)a+JOB_CONTEXT_PREFIX;
}
/* The previous execution's native writes (including staging, DMA and
 * interpreter stores) are tracked by Windows for this allocation. Clear
 * all dirty pages' intersections with LS; clean pages are still zero from
 * the previous successful reset. The caller must reset the watch only
 * AFTER clearing the non-LS context fields and BEFORE staging any bytes. */
static int job_context_clear_watched_ls(void* p,void* ls,size_t bytes)
{
 job_context_alloc* a=job_context_header(p);
 if(!a->tracking)return 0;
 if((uintptr_t)ls<(uintptr_t)p || (uintptr_t)ls-(uintptr_t)p>a->bytes ||
    bytes>a->bytes-((uintptr_t)ls-(uintptr_t)p))return 0;
 void* pages[512];ULONG_PTR count=512;ULONG granularity=0;
 const size_t total=a->bytes+JOB_CONTEXT_PREFIX;
 if(GetWriteWatch(0,a,total,pages,&count,&granularity)!=0 ||
    !granularity || count>512) {
  a->tracking=0;return 0;
 }
 const uintptr_t lo=(uintptr_t)ls,hi=lo+bytes;
 for(ULONG_PTR i=0;i<count;++i) {
  const uintptr_t start=(uintptr_t)pages[i],end=start+granularity;
  if(end<start){a->tracking=0;return 0;}
  const uintptr_t first=start>lo?start:lo,last=end<hi?end:hi;
  if(first<last)memset((void*)first,0,last-first);
 }
 return 1;
}
static void job_context_reset_watch(void* p)
{
 job_context_alloc* a=job_context_header(p);
 if(a->tracking && ResetWriteWatch(a,a->bytes+JOB_CONTEXT_PREFIX)!=0)a->tracking=0;
}
static BOOL CALLBACK job_context_key_init(PINIT_ONCE once, PVOID arg, PVOID* context)
{
 (void)once; (void)arg; (void)context;
 s_job_context_key = FlsAlloc(job_context_destroy);
 return TRUE;
}
static int job_context_key_ready(void)
{
 InitOnceExecuteOnce(&s_job_context_once, job_context_key_init, NULL, NULL);
 return s_job_context_key != FLS_OUT_OF_INDEXES;
}
static void* job_context_take(size_t bytes)
{
 if (job_context_key_ready()) {
  void* p = FlsGetValue(s_job_context_key);
  if (p && FlsSetValue(s_job_context_key, NULL)) {
   if(job_context_header(p)->bytes==bytes)return p;
   job_context_destroy(p);
  }
 }
 return job_context_new(bytes);
}
static void job_context_put(void* p)
{
 if (job_context_key_ready() && !FlsGetValue(s_job_context_key) && FlsSetValue(s_job_context_key,p)) return;
 job_context_destroy(p);
}
#else
#include <pthread.h>
static int job_context_clear_watched_ls(void* p,void* ls,size_t bytes)
{(void)p;(void)ls;(void)bytes;return 0;}
static void job_context_reset_watch(void* p){(void)p;}
static pthread_key_t s_job_context_key;
static pthread_once_t s_job_context_once = PTHREAD_ONCE_INIT;
static int s_job_context_key_valid;
static void job_context_key_init(void) { s_job_context_key_valid = pthread_key_create(&s_job_context_key, free) == 0; }
static int job_context_key_ready(void) { pthread_once(&s_job_context_once, job_context_key_init); return s_job_context_key_valid; }
static void* job_context_take(size_t bytes)
{
 if (job_context_key_ready()) {
  void* p = pthread_getspecific(s_job_context_key);
  if (p && !pthread_setspecific(s_job_context_key,NULL)) return p;
 }
 return malloc(bytes);
}
static void job_context_put(void* p)
{
 if (job_context_key_ready() && !pthread_getspecific(s_job_context_key) && !pthread_setspecific(s_job_context_key,p)) return;
 free(p);
}
#endif
#endif
