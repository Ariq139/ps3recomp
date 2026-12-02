#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../libs/video/rsx_gpu_upload_policy.h"

typedef struct { int gpu_ok, host_ok, gpu_calls, host_calls; } Mock;
static int attempt(void* p, int gpu)
{
    Mock* m = p;
    if (gpu) { ++m->gpu_calls; return m->gpu_ok; }
    ++m->host_calls; return m->host_ok;
}
int main(void)
{
    assert(rsx_gpu_upload_allowance(0, 1000, 0) == 0);
    assert(rsx_gpu_upload_allowance(1, 1000, 1001) == 0);
    assert(rsx_gpu_upload_allowance(1, 1000, 1000) == 0);
    assert(rsx_gpu_upload_allowance(1, UINT64_MAX, 0) == UINT64_MAX / 8u);
    uint64_t cap = rsx_gpu_upload_allowance(1, 1000, 200);
    Mock m = {1, 1, 0, 0};
    assert(cap == 100);
    assert(rsx_gpu_upload_try(&cap, 50, 0, attempt, &m) == 1);
    assert(cap == 100 && !m.gpu_calls && m.host_calls == 1);
    assert(rsx_gpu_upload_try(&cap, 60, 1, attempt, &m) == 2);
    assert(cap == 40 && m.gpu_calls == 1 && m.host_calls == 1);
    assert(rsx_gpu_upload_try(&cap, 41, 1, attempt, &m) == 1);
    assert(cap == 40 && m.gpu_calls == 1 && m.host_calls == 2);
    m.gpu_ok = 0;
    assert(rsx_gpu_upload_try(&cap, 40, 1, attempt, &m) == 1);
    assert(cap == 40 && m.gpu_calls == 2 && m.host_calls == 3);
    m.host_ok = 0;
    assert(!rsx_gpu_upload_try(&cap, 40, 1, attempt, &m));
    assert(cap == 40 && m.gpu_calls == 3 && m.host_calls == 4);
    m.gpu_ok = 1;
    assert(rsx_gpu_upload_try(&cap, 40, 1, attempt, &m) == 2);
    assert(!cap);
    assert(!rsx_gpu_upload_try(&cap, 1, 1, attempt, &m));
    puts("GPU upload policy: capability/budget cap, fallback and accounting PASS");
    return 0;
}
