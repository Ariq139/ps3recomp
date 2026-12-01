#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>
#include "../p5_feb16/jq_worker_defaults.h"

static void set_option(const char* name, const char* value)
{
#ifdef _WIN32
    assert(_putenv_s(name, value ? value : "") == 0);
#else
    if (value) assert(setenv(name, value, 1) == 0);
    else assert(unsetenv(name) == 0);
#endif
}

int main(void)
{
    const char* names[] = {"SPURS_JQ_WORKERS", "SPURS_JQ_ALLOC_RECYCLE",
        "SPURS_JQ_SHARED_FINGERPRINT", "SPURS_JQ_PERSIST_IMAGES", "SPU_JOB_RESET_RANGES",
        "SPU_MFC_LOOKUP_CACHE", "SPU_MFC_RECYCLE"};
    const unsigned n = sizeof(names) / sizeof(names[0]);
    for (unsigned i = 0; i < n; ++i) set_option(names[i], NULL);
    p5_feb16_set_jq_worker_default();
    for (unsigned i = 0; i < n; ++i) {
#if defined(PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS)
        assert(getenv(names[i]) && !strcmp(getenv(names[i]), i ? "1" : "2"));
#else
        assert(!getenv(names[i]));
#endif
        set_option(names[i], "0");
    }
    const char* overrides[] = {"0", "1", "2", "4", "6"};
    for (unsigned i = 0; i < sizeof(overrides)/sizeof(overrides[0]); ++i) {
        set_option(names[0], overrides[i]);
        p5_feb16_set_jq_worker_default();
        assert(!strcmp(getenv(names[0]), overrides[i]));
        for (unsigned j = 1; j < n; ++j) assert(!strcmp(getenv(names[j]), "0"));
    }
    for (unsigned i = 0; i < n; ++i) set_option(names[i], NULL);
    return 0;
}
