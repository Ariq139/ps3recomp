#include "../p5_host_optimization_defaults.h"
#include <cstring>

static int set_value(const char* name, const char* value)
{
#ifdef _WIN32
    return _putenv_s(name, value ? value : "");
#else
    return value ? setenv(name, value, 1) : unsetenv(name);
#endif
}

int main()
{
    // Independent expectations: catch missing flags or changed defaults.
    const struct { const char* name; const char* value; } expected[] = {
        {"SPURS_JQ_SHARE_IMAGES", "1"},
        {"RSX_D3D12_SAMPLER_KEY_CACHE", "1"},
        {"RSX_D3D12_INDEX_CACHE", "1"},
        {"RSX_SPLIT_VP_SNAPSHOT", "1"},
        {"RSX_D3D12_STATE_CACHE", "1"},
        {"RSX_D3D12_SRV_BATCH", "1"},
        {"RSX_D3D12_LAST_PSO", "1"},
        {"RSX_FP_METADATA_ASSOC", "1"},
        {"RSX_FP_METADATA_PARTIAL_REFRESH", "1"},
        {"RSX_FP_METADATA_LAZY_CONSTANTS", "1"},
        {"RSX_D3D12_FP_CONSTANT_REUSE", "1"},
        {"RSX_RAW_INDEX_SIMD", "1"},
        {"RSX_RAW_PRIMITIVE_SIMD", "1"},
        {"RSX_RAW_RESTART", "1"},
        {"RSX_RAW_COALESCE", "1"},
        {"RSX_RAW_FREQUENCY_RANGE", "1"},
        {"RSX_RAW_UPLOAD_ASSOC", "1"},
        {"RSX_RAW_SHARED_BOUNDS", "1"},
        {"GCM_FIFO_HISTORY", "0"},
        {"RSX_LIVE_INDEX_CACHE", "1"},
        {"RSX_LIVE_FP_CONSTANT_REUSE", "1"},
        {"RSX_LD_PARALLEL_TEXTURE_HASH", "1"},
        {"RSX_LD_TEXTURE_LRU", "1"},
    };
    for (const auto& e : expected)
        if (set_value(e.name, nullptr)) return 1;
    if (set_value("RSX_LIVE_DRAW", nullptr)) return 1;
    p5_set_host_optimization_defaults();
    for (const auto& e : expected)
        if (std::strcmp(p5_env_value(e.name), e.value)) return 2;
    if (getenv("RSX_LIVE_DRAW")) return 3;
    for (const auto& e : expected)
        if (set_value(e.name, e.value[0] == '1' ? "0" : "1")) return 4;
    if (set_value("RSX_LIVE_DRAW", "0")) return 4;
    p5_set_host_optimization_defaults();
    for (const auto& e : expected)
        if (std::strcmp(p5_env_value(e.name), e.value[0] == '1' ? "0" : "1")) return 5;
    if (std::strcmp(p5_env_value("RSX_LIVE_DRAW"), "0")) return 6;
    return 0;
}
