#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../include/ps3emu/ps3_opt_env.h"

static const char *group_name, *group_value, *legacy_name, *legacy_value;
static const char* lookup(const char* name)
{
    if (legacy_name && !strcmp(name, legacy_name)) return legacy_value;
    if (group_name && !strcmp(name, group_name)) return group_value;
    return NULL;
}
static void expect(const char* name, const char* value)
{
    const char* got = ps3_opt_resolve(name, lookup);
    assert(value ? got && !strcmp(value, got) : !got);
}
int main(void)
{
    /* All grouped switches must preserve absent and explicitly supplied
     * values. Boolean groups must enable/disable every mapped feature. */
    for (size_t i = 0; i < sizeof(ps3_opt_rules) / sizeof(ps3_opt_rules[0]); ++i) {
        const ps3_opt_rule* r = &ps3_opt_rules[i];
        group_name = r->group; legacy_name = r->legacy;
        group_value = legacy_value = NULL;
        expect(r->legacy, NULL);
        group_value = "not-a-mode";
        expect(r->legacy, NULL);
        if (r->kind == PS3_OPT_BOOL) {
            group_value = "1"; expect(r->legacy, "1");
            group_value = "0"; expect(r->legacy, "0");
        }
        group_value = r->kind == PS3_OPT_BOOL ? "1" :
            r->kind == PS3_OPT_REMAP ? "AUTO" :
            r->kind == PS3_OPT_GPU_UPLOAD ? "ALL" : "ARENA";
        expect(r->legacy, "1");
        legacy_value = "0"; expect(r->legacy, "0");
        legacy_value = ""; expect(r->legacy, "");
        legacy_value = "custom"; expect(r->legacy, "custom");
        legacy_value = NULL;
        expect("UNRELATED_FLAG", NULL);
        for (size_t j = 0; j < i; ++j)
            assert(strcmp(ps3_opt_rules[j].legacy, r->legacy));
    }
    legacy_name = NULL;
    group_name = "RSX_REMAP";
    const char* modes[] = {"HASH", "OFF", "FAST", "DIRECT", "FLAT", "AUTO"};
    const int masks[] = {0, 0, 1, 2, 4, 7};
    for (unsigned i = 0; i < sizeof(masks)/sizeof(masks[0]); ++i) {
        group_value = modes[i];
        expect("PS3RECOMP_REMAP_FAST", masks[i]&1 ? "1" : "0");
        expect("PS3RECOMP_REMAP_DIRECT", masks[i]&2 ? "1" : "0");
        expect("PS3RECOMP_REMAP_FLAT", masks[i]&4 ? "1" : "0");
    }
    group_name = "RSX_GPU_UPLOAD";
    group_value = "OFF";
    expect("RSX_GPU_UPLOAD_HEAPS", "0"); expect("RSX_GPU_UPLOAD_VERTEX", "0");
    group_value = "CONSTANTS";
    expect("RSX_GPU_UPLOAD_HEAPS", "1"); expect("RSX_GPU_UPLOAD_VERTEX", "0");
    group_value = "ALL";
    expect("RSX_GPU_UPLOAD_HEAPS", "1"); expect("RSX_GPU_UPLOAD_VERTEX", "1");
    group_name = "SPURS_JQ_DESCRIPTOR_MODE";
    group_value = "LEGACY";
    expect("SPURS_JQ_DESCRIPTOR_RECYCLE", "0"); expect("PS3RECOMP_DESCRIPTOR_ARENA", "0");
    group_value = "RECYCLE";
    expect("SPURS_JQ_DESCRIPTOR_RECYCLE", "1"); expect("PS3RECOMP_DESCRIPTOR_ARENA", "0");
    group_value = "ARENA";
    expect("SPURS_JQ_DESCRIPTOR_RECYCLE", "1"); expect("PS3RECOMP_DESCRIPTOR_ARENA", "1");
    printf("Grouped environment settings: %zu aliases, mode selection and legacy precedence PASS\n",
           sizeof(ps3_opt_rules)/sizeof(ps3_opt_rules[0]));
    return 0;
}
