#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>
#include "../p5_feb16/jq_worker_defaults.h"

static void set_workers(const char* value)
{
#ifdef _WIN32
    assert(_putenv_s("SPURS_JQ_WORKERS", value ? value : "") == 0);
#else
    if (value) assert(setenv("SPURS_JQ_WORKERS", value, 1) == 0);
    else assert(unsetenv("SPURS_JQ_WORKERS") == 0);
#endif
}

int main(void)
{
    set_workers(NULL);
    p5_feb16_set_jq_worker_default();
#if defined(PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS)
    assert(getenv("SPURS_JQ_WORKERS") && !strcmp(getenv("SPURS_JQ_WORKERS"), "2"));
#else
    assert(!getenv("SPURS_JQ_WORKERS"));
#endif
    const char* overrides[] = {"0", "1", "2", "4", "6"};
    for (unsigned i = 0; i < sizeof(overrides)/sizeof(overrides[0]); ++i) {
        set_workers(overrides[i]);
        p5_feb16_set_jq_worker_default();
        assert(!strcmp(getenv("SPURS_JQ_WORKERS"), overrides[i]));
    }
    set_workers(NULL);
    return 0;
}
