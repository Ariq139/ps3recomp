#ifndef PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS_H
#define PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS_H

#include <stdio.h>
#include <stdlib.h>
#include "include/ps3emu/ps3_opt_env.h"

static inline void p5_set_env_default(const char* name, const char* value)
{
    /* Explicit group values must take precedence over title defaults. */
    if (ps3_opt_env(name)) return;
#ifdef _WIN32
    if (_putenv_s(name, value) != 0)
#else
    if (setenv(name, value, 0) != 0)
#endif
        fprintf(stderr, "[host-opt] unable to set %s\n", name);
}

static inline const char* p5_env_value(const char* name)
{
    const char* value = ps3_opt_env(name);
    return value ? value : "unset";
}

/* A single list drives default application and startup diagnostics. */
static const struct {
    const char* name;
    const char* value;
} p5_host_optimization_defaults[] = {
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
    /* Optional live-draw renderer only; never selects the renderer. */
    {"RSX_LIVE_INDEX_CACHE", "1"},
    {"RSX_LIVE_FP_CONSTANT_REUSE", "1"},
    {"RSX_LD_PARALLEL_TEXTURE_HASH", "1"},
    {"RSX_LD_TEXTURE_LRU", "1"},
};

static inline void p5_set_host_optimization_defaults(void)
{
    const size_t count = sizeof(p5_host_optimization_defaults) /
                         sizeof(p5_host_optimization_defaults[0]);
#if defined(PS3RECOMP_P5_HOST_OPTIMIZATION_DEFAULTS)
    /* Environment-provided values always win, including an explicit "0". */
    for (size_t i = 0; i < count; ++i)
        p5_set_env_default(p5_host_optimization_defaults[i].name,
                           p5_host_optimization_defaults[i].value);
#endif
    fprintf(stderr, "[host-opt]");
    for (size_t i = 0; i < count; ++i)
        fprintf(stderr, " %s=%s", p5_host_optimization_defaults[i].name,
                p5_env_value(p5_host_optimization_defaults[i].name));
    fprintf(stderr, " RSX_LIVE_DRAW=%s\n", p5_env_value("RSX_LIVE_DRAW"));
}

#endif
