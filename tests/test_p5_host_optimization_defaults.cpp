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

static const char* override_value(const char* value)
{
    return std::strcmp(value, "64") == 0 ? "16" : value[0] == '1' ? "0" : "1";
}

int main()
{
    // Independent expectations: catch missing flags or changed defaults.
    const struct { const char* name; const char* value; } expected[] = {
        {"SPURS_JQ_SHARE_IMAGES", "1"},
        {"RSX_D3D12_SAMPLER_KEY_CACHE", "1"},
        {"RSX_D3D12_INDEX_CACHE", "1"},
        {"RSX_D3D12_SURFACE_MEMBERSHIP", "1"},
        {"RSX_D3D12_TEXTURE_PICKER", "1"},
        {"RSX_D3D12_SAMPLER_TABLE_INDEX", "1"},
        {"RSX_RAW_UPLOAD_CACHE_SLOTS", "64"},
        {"RSX_VP_BULK_UPLOAD", "1"},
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
        {"RSX_D3D12_SAMPLER_KEY_RECENT", "1"},
        {"RSX_D3D12_SRV_TABLE_INDEX", "1"},
        {"RSX_D3D12_SRV_SPARSE_RESET", "1"},
        {"RSX_D3D12_SRV_BATCH_PINSET", "1"},
        {"SPU_DISPATCH_CACHE_ASSOC", "1"},
        {"SPU_MT_OVERLAY_CACHE", "1"},
        {"RSX_FP_METADATA_DIRTY_MASK", "1"},
        {"PS3RECOMP_VM_WRITE_WATCH", "1"},
        {"RSX_D3D12_TEX_WATCH_SHADOW", "1"},
        {"RSX_D3D12_TEX_WATCH_REUSE", "1"},
        {"RSX_D3D12_TEX_LAYOUT_CACHE", "1"},
        {"PS3RECOMP_SPURS_STORE_WAKE", "1"},
        {"PS3RECOMP_SPU_WATCH_INDEX", "1"},
        {"RSX_RAW_UPLOAD_PERSISTENT", "1"},
        {"RSX_RAW_COALESCE_PREFLIGHT", "1"},
        {"RSX_RAW_COALESCE_PAIR", "1"},
        {"RSX_LIVE_INDEX_CACHE", "1"},
        {"RSX_LIVE_FP_CONSTANT_REUSE", "1"},
        {"RSX_LD_PARALLEL_TEXTURE_HASH", "1"},
        {"RSX_LD_TEXTURE_LRU", "1"},
    };
    static_assert(sizeof(expected) / sizeof(expected[0]) == 44,
                  "expected P5 default count");
    static_assert(sizeof(expected) == sizeof(p5_host_optimization_defaults),
                  "all configured defaults must have independent expectations");
    const char* untouched[] = {"RSX_LIVE_DRAW", "PERF", "PERF_GCM",
        "PS3RECOMP_VM_WRITE_WATCH_STRICT", "SPU_DISPATCH_CACHE", "SPU_DISPATCH_CACHE_MISSES"};
    for (const auto* name : untouched)
        if (set_value(name, nullptr)) return 1;
    for (const auto& e : expected)
        if (set_value(e.name, nullptr)) return 1;
    if (set_value("RSX_LIVE_DRAW", nullptr)) return 1;
    p5_set_host_optimization_defaults();
    for (const auto& e : expected)
#if defined(PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS)
        if (std::strcmp(p5_env_value(e.name), e.value)) return 2;
#else
        if (getenv(e.name)) return 2;
#endif
    for (const auto* name : untouched)
        if (getenv(name)) return 3;
    for (const auto& e : expected)
        if (set_value(e.name, override_value(e.value))) return 4;
    if (set_value("RSX_LIVE_DRAW", "0")) return 4;
    p5_set_host_optimization_defaults();
    for (const auto& e : expected)
        if (std::strcmp(p5_env_value(e.name), override_value(e.value))) return 5;
    if (std::strcmp(p5_env_value("RSX_LIVE_DRAW"), "0")) return 6;
    if (set_value("RSX_RAW_UPLOAD_CACHE_SLOTS", "32")) return 7;
    p5_set_host_optimization_defaults();
    if (std::strcmp(p5_env_value("RSX_RAW_UPLOAD_CACHE_SLOTS"), "32")) return 8;
    /* A group is a default for its members, not a new environment mutation.
     * The P5 runner must neither override it nor synthesize legacy variables. */
    if (set_value("RSX_RAW_INDEX_SIMD", nullptr) ||
        set_value("RSX_RAW_PRIMITIVE_SIMD", nullptr) ||
        set_value("RSX_VERTEX_SIMD", "0") ||
        set_value("SPURS_JQ_SHARE_IMAGES", nullptr) ||
        set_value("SPURS_JQ_IMAGE_CACHE", "1")) return 9;
    p5_set_host_optimization_defaults();
    if (getenv("RSX_RAW_INDEX_SIMD") || getenv("RSX_RAW_PRIMITIVE_SIMD") ||
        getenv("SPURS_JQ_SHARE_IMAGES")) return 10;
    if (std::strcmp(p5_env_value("RSX_RAW_INDEX_SIMD"), "0") ||
        std::strcmp(p5_env_value("RSX_RAW_PRIMITIVE_SIMD"), "0") ||
        std::strcmp(p5_env_value("SPURS_JQ_SHARE_IMAGES"), "1")) return 11;
    if (set_value("RSX_RAW_INDEX_SIMD", "1")) return 12;
    p5_set_host_optimization_defaults();
    if (std::strcmp(p5_env_value("RSX_RAW_INDEX_SIMD"), "1")) return 13;
    return 0;
}
