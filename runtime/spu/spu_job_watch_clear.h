#ifndef PS3RECOMP_SPU_JOB_WATCH_CLEAR_H
#define PS3RECOMP_SPU_JOB_WATCH_CLEAR_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* Clear only the intersections of reported dirty pages with the requested
 * LS interval. No assumption about sorted or unique page addresses. An
 * invalid extent requests the caller's full-reset fallback. */
static inline int spu_job_watch_clear(void* ls,size_t bytes,void* const* pages,
                                      size_t count,size_t granularity)
{
    const uintptr_t lo=(uintptr_t)ls;
    if (!granularity || bytes>UINTPTR_MAX-lo) return 0;
    const uintptr_t hi=lo+bytes;
    for (size_t i=0;i<count;++i) {
        const uintptr_t start=(uintptr_t)pages[i];
        if (granularity>UINTPTR_MAX-start) return 0;
        const uintptr_t end=start+granularity;
        const uintptr_t first=start>lo?start:lo,last=end<hi?end:hi;
        if (first<last) memset((void*)first,0,last-first);
    }
    return 1;
}
#endif
