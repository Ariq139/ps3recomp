#ifndef PS3RECOMP_SPU_NATIVE_WORKER_POOL_H
#define PS3RECOMP_SPU_NATIVE_WORKER_POOL_H
#include "spu_native_parallel.h"

/* Explicit lifetime, one owner, synchronous batches. Initialize/destroy
 * on that owner, never copy an initialized pool, never reenter the same
 * pool from a callback. The pure-element/replay requirements of the
 * original executor still apply. No guest state is retained by workers.
 * A pool has at most three background threads and one caller chunk. */
typedef struct spu_native_pool spu_native_pool;
typedef struct {
    spu_native_pool* pool;
    unsigned index;
#ifdef _WIN32
    HANDLE thread, start, done;
#else
    pthread_t thread;
#endif
} spu_native_pool_worker;
struct spu_native_pool {
    spu_native_pool_worker worker[3];
    spu_native_chunk chunk[4];
    unsigned count; /* number of successfully created background workers */
    int stopping;
#ifndef _WIN32
    pthread_mutex_t mutex;
    pthread_cond_t start, done;
    unsigned pending;
    uint64_t generation;
#endif
};

#ifdef _WIN32
static unsigned __stdcall spu_native_pool_thread(void* opaque)
{
    spu_native_pool_worker* w=(spu_native_pool_worker*)opaque;
    spu_native_pool* p=w->pool;
    for (;;) {
        if(WaitForSingleObject(w->start,INFINITE)!=WAIT_OBJECT_0)abort();
        if(p->stopping)return 0;
        spu_native_worker(&p->chunk[w->index+1u]);
        if(!SetEvent(w->done))abort();
    }
}
#else
static void* spu_native_pool_thread(void* opaque)
{
    spu_native_pool_worker* w=(spu_native_pool_worker*)opaque;
    spu_native_pool* p=w->pool;
    uint64_t seen=0;
    if(pthread_mutex_lock(&p->mutex))abort();
    for (;;) {
        while(!p->stopping && seen==p->generation)
            if(pthread_cond_wait(&p->start,&p->mutex))abort();
        if(p->stopping)break;
        seen=p->generation;
        if(pthread_mutex_unlock(&p->mutex))abort();
        spu_native_worker(&p->chunk[w->index+1u]);
        if(pthread_mutex_lock(&p->mutex))abort();
        if(!--p->pending && pthread_cond_signal(&p->done))abort();
    }
    if(pthread_mutex_unlock(&p->mutex))abort();
    return NULL;
}
#endif

/* Only a successfully initialized, idle pool may be destroyed. */
static inline void spu_native_pool_destroy(spu_native_pool* p)
{
#ifdef _WIN32
    p->stopping=1;
    for(unsigned i=0;i<p->count;++i)
        if(!SetEvent(p->worker[i].start))abort();
    for(unsigned i=0;i<p->count;++i) {
        spu_native_pool_worker* w=&p->worker[i];
        if(WaitForSingleObject(w->thread,INFINITE)!=WAIT_OBJECT_0)abort();
        CloseHandle(w->thread);CloseHandle(w->start);CloseHandle(w->done);
    }
#else
    if(pthread_mutex_lock(&p->mutex))abort();
    p->stopping=1;
    if(pthread_cond_broadcast(&p->start) || pthread_mutex_unlock(&p->mutex))abort();
    for(unsigned i=0;i<p->count;++i)
        if(pthread_join(p->worker[i].thread,NULL))abort();
    if(pthread_cond_destroy(&p->done) || pthread_cond_destroy(&p->start) ||
       pthread_mutex_destroy(&p->mutex))abort();
#endif
    memset(p,0,sizeof(*p));
}
static inline int spu_native_pool_init(spu_native_pool* p,unsigned workers)
{
    if(!p)return 0;
    memset(p,0,sizeof(*p));
    if(workers>4u)workers=4u;
#ifndef _WIN32
    if(pthread_mutex_init(&p->mutex,NULL))return 0;
    if(pthread_cond_init(&p->start,NULL)) {
        pthread_mutex_destroy(&p->mutex);return 0;
    }
    if(pthread_cond_init(&p->done,NULL)) {
        pthread_cond_destroy(&p->start);pthread_mutex_destroy(&p->mutex);return 0;
    }
#endif
    /* Partial creation is a valid smaller pool, including serial fallback. */
    for(unsigned i=0;i+1u<workers;++i) {
        spu_native_pool_worker* w=&p->worker[i];
        w->pool=p;w->index=i;
#ifdef _WIN32
        w->start=CreateEventW(NULL,FALSE,FALSE,NULL);
        w->done=CreateEventW(NULL,FALSE,FALSE,NULL);
        if(w->start && w->done)
            w->thread=(HANDLE)_beginthreadex(NULL,0,spu_native_pool_thread,w,0,NULL);
        if(!w->thread) {
            if(w->start)CloseHandle(w->start);
            if(w->done)CloseHandle(w->done);
            memset(w,0,sizeof(*w));break;
        }
#else
        if(pthread_create(&w->thread,NULL,spu_native_pool_thread,w))break;
#endif
        ++p->count;
    }
    return 1;
}

static inline int spu_native_parallel_elements_pool(spu_native_pool* p,
    const void* input,size_t in_stride,void* output,size_t out_stride,
    size_t count,size_t min_parallel,spu_pure_element_fn fn)
{
    if(!count)return 1;
    /* Null pool or small batch retains the same serial validation path. */
    if(!p || !p->count || count<min_parallel || count<p->count+1u)
        return spu_native_parallel_elements(input,in_stride,output,out_stride,
            count,1,min_parallel,fn);
    if(!input || !output || !fn || !in_stride || !out_stride ||
       count>SIZE_MAX/in_stride || count>SIZE_MAX/out_stride)return 0;
    const uintptr_t ip=(uintptr_t)input,op=(uintptr_t)output;
    const size_t ib=count*in_stride,ob=count*out_stride;
    if(ib>UINTPTR_MAX-ip || ob>UINTPTR_MAX-op ||
       (ip<op+ob && op<ip+ib))return 0;
    fenv_t env;
    if(fegetenv(&env))
        return spu_native_parallel_elements(input,in_stride,output,out_stride,
            count,1,min_parallel,fn);
    const unsigned workers=p->count+1u;
    const size_t each=count/workers,rest=count%workers;
    size_t offset=0;
#ifndef _WIN32
    if(pthread_mutex_lock(&p->mutex))abort();
#endif
    for(unsigned i=0;i<workers;++i) {
        spu_native_chunk* c=&p->chunk[i];
        c->input=(const unsigned char*)input+offset*in_stride;
        c->output=(unsigned char*)output+offset*out_stride;
        c->count=each+(i<rest);c->in_stride=in_stride;c->out_stride=out_stride;
        c->fn=fn;memcpy(&c->env,&env,sizeof env);c->ran=0;
#if defined(__SSE__) || defined(_M_X64)
        c->mxcsr=_mm_getcsr();
#endif
        offset+=c->count;
    }
#ifdef _WIN32
    for(unsigned i=0;i<p->count;++i)
        if(!SetEvent(p->worker[i].start))abort();
#else
    p->pending=p->count;
    ++p->generation;
    if(pthread_cond_broadcast(&p->start) || pthread_mutex_unlock(&p->mutex))abort();
#endif
    spu_native_chunk_run(&p->chunk[0]);
#ifdef _WIN32
    for(unsigned i=0;i<p->count;++i)
        if(WaitForSingleObject(p->worker[i].done,INFINITE)!=WAIT_OBJECT_0)abort();
#else
    if(pthread_mutex_lock(&p->mutex))abort();
    while(p->pending)
        if(pthread_cond_wait(&p->done,&p->mutex))abort();
    if(pthread_mutex_unlock(&p->mutex))abort();
#endif
    for(unsigned i=1;i<workers;++i)
        if(!p->chunk[i].ran)spu_native_chunk_run(&p->chunk[i]);
    /* Completed callbacks must never leave borrowed pointers in the pool. */
    memset(p->chunk,0,sizeof(p->chunk));
    return 1;
}
#endif
