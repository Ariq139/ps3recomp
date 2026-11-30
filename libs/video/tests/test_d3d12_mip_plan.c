#include "../rsx_d3d12_mip_plan.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    uint64_t total = 0, end = 0;
    uint32_t stride = 0, bytes = 0;
    /* 4x4, 2x2, 1x1 RGBA8 levels, including a padded level-zero row. */
    assert(rsx_d3d12_mip_span_add(&total, 0, 32, 4, 128));
    assert(rsx_d3d12_mip_span_add(&total, 128, 8, 2, 16));
    assert(rsx_d3d12_mip_span_add(&total, 144, 4, 1, 4));
    assert(total == 148);
    assert(rsx_d3d12_mip_span_finish(total, 1, &stride, &bytes));
    assert(stride == 148 && bytes == 148);
    assert(rsx_d3d12_mip_span_finish(total, 6, &stride, &bytes));
    assert(stride == 256 && bytes == 1536);
    assert(!rsx_d3d12_mip_span_add(&total, 147, 4, 1, 4));
    assert(!rsx_d3d12_mip_span_add(&total, 148, 0xffffffffu, 2, 0xfffffffeu));
    assert(!rsx_d3d12_mip_span_add(&total, 148, 0, 1, 0));
    assert(!rsx_d3d12_mip_span_finish(UINT32_MAX, 6, &stride, &bytes));
    assert(!rsx_d3d12_mip_span_finish(0, 1, &stride, &bytes));
    assert(!rsx_d3d12_mip_span_finish(128, 2, &stride, &bytes));
    /* Tiny compressed mip/face: one block row, 8 bytes, padded to 256.
     * The old unaligned second face at offset 256 was illegal. */
    assert(rsx_d3d12_upload_range(0, 256, 1, 8, &end));
    assert(end == 256);
    assert(!rsx_d3d12_upload_range(256, 256, 1, 8, &end));
    assert(rsx_d3d12_upload_range(512, 256, 1, 8, &end));
    assert(end == 768);
    assert(rsx_d3d12_upload_range(1024, 512, 3, 300, &end));
    assert(end == 2560);
    assert(!rsx_d3d12_upload_range(2048, 256, 1, 8, &end));
    assert(!rsx_d3d12_upload_range(2560, 255, 1, 8, &end));
    assert(!rsx_d3d12_upload_range(2560, 256, 1, 257, &end));
    assert(!rsx_d3d12_upload_range(UINT64_MAX - 511, 512, 2, 8, &end));
    assert(!rsx_d3d12_upload_range(2560, 256, 0, 8, &end));
    puts("D3D12 mip plan regression passed");
    return 0;
}
