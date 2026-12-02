#ifndef PS3RECOMP_SPU_NATIVE_PARALLEL_H
#define PS3RECOMP_SPU_NATIVE_PARALLEL_H
/* Experimental pure-element kernel executor. Not a guest scheduler.
 * A caller must prove each element independent and replay its serial/native
 * implementation before using this with real title work. Never pass live
 * spu_context, guest memory, channels, DMA, reservation or other shared
 * architectural state to a callback. Input and output ranges must be disjoint.
 * Callbacks must not depend on or publish host floating-point exception flags.
 * All workers join before return. Small batches and thread failures run serially.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <fenv.h>
#ifdef _WIN32
#include <windows.h>
#include <process.h>
#else
#include <pthread.h>
#endif
#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#define SPU_NATIVE_PARALLEL_MXCSR 1
#endif

typedef void (*spu_pure_element_fn)(const void*,void*);
typedef struct {
    const unsigned char* input;
    unsigned char* output;
    size_t count,in_stride,out_stride;
    spu_pure_element_fn fn;
    fenv_t env;
#ifdef SPU_NATIVE_PARALLEL_MXCSR
    unsigned mxcsr;
#endif
    int ran;
} spu_native_chunk;
static inline void spu_native_chunk_run(spu_native_chunk* c)
{
    for (size_t i=0;i<c->count;++i)
        c->fn(c->input+i*c->in_stride,c->output+i*c->out_stride);
    c->ran=1;
}
#ifdef _WIN32
static unsigned __stdcall spu_native_worker(void* arg)
#else
static void* spu_native_worker(void* arg)
#endif
{
    spu_native_chunk* c=(spu_native_chunk*)arg;
    if (fesetenv(&c->env)==0) {
#ifdef SPU_NATIVE_PARALLEL_MXCSR
        _mm_setcsr(c->mxcsr);
#endif
        spu_native_chunk_run(c);
    }
    return 0;
}
/* Return 0 without writing for invalid ranges; otherwise perform all elements.
 * Caller supplies an experimentally justified worker count and minimum batch.
 * This initial bounded implementation is for large pure kernels only; do not
 * spawn OS threads for each small SPURS job. */
static inline int spu_native_parallel_elements(const void* input,size_t in_stride,
    void* output,size_t out_stride,size_t count,unsigned workers,
    size_t min_parallel,spu_pure_element_fn fn)
{
    if (!count) return 1;
    if (!input || !output || !fn || !in_stride || !out_stride ||
        count>SIZE_MAX/in_stride || count>SIZE_MAX/out_stride) return 0;
    uintptr_t ip=(uintptr_t)input,op=(uintptr_t)output;
    size_t in_bytes=count*in_stride,out_bytes=count*out_stride;
    if (in_bytes>UINTPTR_MAX-ip || out_bytes>UINTPTR_MAX-op ||
        (ip<op+out_bytes && op<ip+in_bytes)) return 0;
    if (workers>4) workers=4;
    if (workers>count) workers=(unsigned)count;
    spu_native_chunk c[4];
    memset(c,0,sizeof(c));
    c[0].input=(const unsigned char*)input;
    c[0].output=(unsigned char*)output;
    c[0].count=count; c[0].in_stride=in_stride; c[0].out_stride=out_stride; c[0].fn=fn;
    if (workers<2 || count<min_parallel || fegetenv(&c[0].env)) {
        spu_native_chunk_run(&c[0]); return 1;
    }
#ifdef SPU_NATIVE_PARALLEL_MXCSR
    c[0].mxcsr=_mm_getcsr();
#endif
    const size_t each=count/workers,remainder=count%workers;
    size_t offset=0;
    for (unsigned i=0;i<workers;++i) {
        if (i) c[i]=c[0];
        c[i].input=(const unsigned char*)input+offset*in_stride;
        c[i].output=(unsigned char*)output+offset*out_stride;
        c[i].count=each+(i<remainder);
        offset+=c[i].count;
    }
#ifdef _WIN32
    HANDLE threads[4]={0};
    for (unsigned i=1;i<workers;++i)
        threads[i]=(HANDLE)_beginthreadex(NULL,0,spu_native_worker,&c[i],0,NULL);
#else
    pthread_t threads[4];
    int started[4]={0};
    for (unsigned i=1;i<workers;++i)
        started[i]=pthread_create(&threads[i],NULL,spu_native_worker,&c[i])==0;
#endif
    spu_native_chunk_run(&c[0]);
    for (unsigned i=1;i<workers;++i) {
#ifdef _WIN32
        if (threads[i]) {
            if (WaitForSingleObject(threads[i],INFINITE)!=WAIT_OBJECT_0) abort();
            CloseHandle(threads[i]);
        }
#else
        if (started[i] && pthread_join(threads[i],NULL)) abort();
#endif
        if (!c[i].ran) spu_native_chunk_run(&c[i]);
    }
    return 1;
}
#undef SPU_NATIVE_PARALLEL_MXCSR
#endif
