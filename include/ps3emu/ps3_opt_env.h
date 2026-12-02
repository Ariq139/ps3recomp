#ifndef PS3EMU_PS3_OPT_ENV_H
#define PS3EMU_PS3_OPT_ENV_H

#include <stdlib.h>
#include <string.h>

/* Grouped launch settings are defaults for existing individual switches.
 * Do not mutate the process environment here: explicit legacy values (even
 * empty strings) retain their original caller-specific interpretation.
 * Unset or invalid groups leave the original defaults alone. Call from
 * existing initialization/cached flag reads, not from new hot-path probes. */
enum ps3_opt_kind { PS3_OPT_BOOL, PS3_OPT_REMAP, PS3_OPT_GPU_UPLOAD, PS3_OPT_DESCRIPTOR };

typedef struct {
    const char* legacy;
    const char* group;
    enum ps3_opt_kind kind;
    unsigned bit;
} ps3_opt_rule;

#define PS3_OPT_SWITCH(legacy, group) {legacy, group, PS3_OPT_BOOL, 1u}
static const ps3_opt_rule ps3_opt_rules[] = {
    {"PS3RECOMP_REMAP_FAST", "RSX_REMAP", PS3_OPT_REMAP, 1u},
    {"PS3RECOMP_REMAP_DIRECT", "RSX_REMAP", PS3_OPT_REMAP, 2u},
    {"PS3RECOMP_REMAP_FLAT", "RSX_REMAP", PS3_OPT_REMAP, 4u},
    {"RSX_GPU_UPLOAD_HEAPS", "RSX_GPU_UPLOAD", PS3_OPT_GPU_UPLOAD, 1u},
    {"RSX_GPU_UPLOAD_VERTEX", "RSX_GPU_UPLOAD", PS3_OPT_GPU_UPLOAD, 2u},
    {"SPURS_JQ_DESCRIPTOR_RECYCLE", "SPURS_JQ_DESCRIPTOR_MODE", PS3_OPT_DESCRIPTOR, 1u},
    {"PS3RECOMP_DESCRIPTOR_ARENA", "SPURS_JQ_DESCRIPTOR_MODE", PS3_OPT_DESCRIPTOR, 2u},
    PS3_OPT_SWITCH("SPURS_JQ_SHARE_IMAGES", "SPURS_JQ_IMAGE_CACHE"),
    PS3_OPT_SWITCH("SPURS_JQ_PERSIST_IMAGES", "SPURS_JQ_IMAGE_CACHE"),
    PS3_OPT_SWITCH("SPURS_JQ_SHARED_FINGERPRINT", "SPURS_JQ_IMAGE_CACHE"),
    PS3_OPT_SWITCH("SPURS_JQ_SELECTIVE_WAKE", "SPURS_JQ_WAKE_OPT"),
    PS3_OPT_SWITCH("SPURS_JQ_TARGETED_WAKE", "SPURS_JQ_WAKE_OPT"),
    PS3_OPT_SWITCH("RSX_RAW_INDEX_SIMD", "RSX_VERTEX_SIMD"),
    PS3_OPT_SWITCH("RSX_RAW_PRIMITIVE_SIMD", "RSX_VERTEX_SIMD"),
    PS3_OPT_SWITCH("RSX_LEGACY_VERTEX_SIMD", "RSX_VERTEX_SIMD"),
    PS3_OPT_SWITCH("RSX_VERTEX_COMPACT_BLOCKS", "RSX_VERTEX_SIMD"),
    PS3_OPT_SWITCH("RSX_RAW_UPLOAD_REUSE", "RSX_RAW_CACHE"),
    PS3_OPT_SWITCH("RSX_RAW_UPLOAD_ASSOC", "RSX_RAW_CACHE"),
    PS3_OPT_SWITCH("RSX_RAW_UPLOAD_PERSISTENT", "RSX_RAW_CACHE"),
    PS3_OPT_SWITCH("RSX_RAW_PLAN_CACHE", "RSX_RAW_CACHE"),
    PS3_OPT_SWITCH("RSX_RAW_COALESCE", "RSX_RAW_DRAW_BATCH"),
    PS3_OPT_SWITCH("RSX_RAW_COALESCE_PREFLIGHT", "RSX_RAW_DRAW_BATCH"),
    PS3_OPT_SWITCH("RSX_RAW_COALESCE_PAIR", "RSX_RAW_DRAW_BATCH"),
    PS3_OPT_SWITCH("RSX_FP_METADATA_ASSOC", "RSX_FP_CACHE"),
    PS3_OPT_SWITCH("RSX_FP_METADATA_PARTIAL_REFRESH", "RSX_FP_CACHE"),
    PS3_OPT_SWITCH("RSX_FP_METADATA_LAZY_CONSTANTS", "RSX_FP_CACHE"),
    PS3_OPT_SWITCH("RSX_FP_METADATA_DIRTY_MASK", "RSX_FP_CACHE"),
    PS3_OPT_SWITCH("RSX_D3D12_FP_CONSTANT_REUSE", "RSX_FP_CACHE"),
    PS3_OPT_SWITCH("RSX_D3D12_SAMPLER_KEY_CACHE", "RSX_D3D12_DESCRIPTOR_CACHE"),
    PS3_OPT_SWITCH("RSX_D3D12_SAMPLER_KEY_RECENT", "RSX_D3D12_DESCRIPTOR_CACHE"),
    PS3_OPT_SWITCH("RSX_D3D12_SAMPLER_TABLE_INDEX", "RSX_D3D12_DESCRIPTOR_CACHE"),
    PS3_OPT_SWITCH("RSX_D3D12_SRV_BATCH", "RSX_D3D12_DESCRIPTOR_CACHE"),
    PS3_OPT_SWITCH("RSX_D3D12_SRV_TABLE_INDEX", "RSX_D3D12_DESCRIPTOR_CACHE"),
    PS3_OPT_SWITCH("RSX_D3D12_SRV_SPARSE_RESET", "RSX_D3D12_DESCRIPTOR_CACHE"),
    PS3_OPT_SWITCH("RSX_D3D12_SRV_BATCH_PINSET", "RSX_D3D12_DESCRIPTOR_CACHE"),
    PS3_OPT_SWITCH("SPU_JOB_RESET_RANGES", "SPU_JOB_STAGING"),
    PS3_OPT_SWITCH("SPU_JOB_RESET_TAIL", "SPU_JOB_STAGING"),
    PS3_OPT_SWITCH("SPU_JOB_COALESCE_DMA", "SPU_JOB_STAGING"),
    PS3_OPT_SWITCH("SPU_MFC_RECYCLE", "SPU_MFC_CACHE"),
    PS3_OPT_SWITCH("SPU_MFC_LOOKUP_CACHE", "SPU_MFC_CACHE"),
    PS3_OPT_SWITCH("SPU_REGISTRY_IMAGE_INDEX", "SPU_LOOKUP_OPT"),
    PS3_OPT_SWITCH("SPU_OVERLAY_SIG_INDEX", "SPU_LOOKUP_OPT"),
    PS3_OPT_SWITCH("SPU_DISPATCH_CACHE_ASSOC", "SPU_LOOKUP_OPT"),
    PS3_OPT_SWITCH("SPU_MT_OVERLAY_CACHE", "SPU_LOOKUP_OPT"),
};
#undef PS3_OPT_SWITCH

static inline int ps3_opt_mask(enum ps3_opt_kind kind, const char* value)
{
    if (!value) return -1;
    switch (kind) {
    case PS3_OPT_BOOL:
        if (!strcmp(value, "0")) return 0;
        if (!strcmp(value, "1")) return 1;
        break;
    case PS3_OPT_REMAP:
        if (!strcmp(value, "HASH") || !strcmp(value, "OFF")) return 0;
        if (!strcmp(value, "FAST")) return 1;
        if (!strcmp(value, "DIRECT")) return 2;
        if (!strcmp(value, "FLAT")) return 4;
        if (!strcmp(value, "AUTO")) return 7;
        break;
    case PS3_OPT_GPU_UPLOAD:
        if (!strcmp(value, "OFF")) return 0;
        if (!strcmp(value, "CONSTANTS")) return 1;
        if (!strcmp(value, "ALL")) return 3;
        break;
    case PS3_OPT_DESCRIPTOR:
        if (!strcmp(value, "LEGACY")) return 0;
        if (!strcmp(value, "RECYCLE")) return 1;
        if (!strcmp(value, "ARENA")) return 3;
        break;
    }
    return -1;
}

static inline const char* ps3_opt_resolve(const char* name,
                                           const char* (*lookup)(const char*))
{
    const char* explicit_value = lookup(name);
    if (explicit_value) return explicit_value;
    for (size_t i = 0; i < sizeof(ps3_opt_rules) / sizeof(ps3_opt_rules[0]); ++i) {
        const ps3_opt_rule* rule = &ps3_opt_rules[i];
        if (strcmp(rule->legacy, name)) continue;
        const int mask = ps3_opt_mask(rule->kind, lookup(rule->group));
        if (mask < 0) return NULL;
        return ((unsigned)mask & rule->bit) ? "1" : "0";
    }
    return NULL;
}

static inline const char* ps3_opt_getenv(const char* name) { return getenv(name); }
static inline const char* ps3_opt_env(const char* name)
{
    return ps3_opt_resolve(name, ps3_opt_getenv);
}
#endif
