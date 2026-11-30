#include "../rsx_d3d12_depth_layout.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    rsx_depth_group groups[8];
    uint32_t table[16] = {0}, count = 0;
    const rsx_depth_key z16 = {0x40000000u, 1280, 1};
    const rsx_depth_key z24 = {0x40000000u, 2560, 2};
    const rsx_depth_key pitch = {0x40000000u, 5120, 2};
    const rsx_depth_key fmt = {0x40000000u, 2560, 1};
    const rsx_depth_key other = {0x40010000u, 2560, 2};
    assert(rsx_depth_key_equal(z16, z24, 0));
    assert(!rsx_depth_key_equal(z16, z24, 1));
    assert(!rsx_depth_key_equal(z24, pitch, 1));
    assert(!rsx_depth_key_equal(z24, fmt, 1));
    assert(!rsx_depth_key_equal(z24, other, 1));
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, z16, 640, 480, 0) == 0);
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, z24, 1280, 360, 0) == 0);
    assert(count == 1 && groups[0].key.format == 1 && groups[0].key.pitch == 2560);
    assert(groups[0].w == 1280 && groups[0].h == 480);
    count = 0;
    memset(table, 0, sizeof(table));
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, z16, 640, 480, 1) == 0);
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, z24, 640, 360, 1) == 1);
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, pitch, 640, 360, 1) == 2);
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, fmt, 640, 360, 1) == 3);
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, other, 640, 360, 1) == 4);
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, z24, 320, 720, 1) == 1);
    assert(count == 5 && groups[1].key.format == 2 && groups[1].key.pitch == 2560);
    assert(groups[1].w == 640 && groups[1].h == 720);
    assert(groups[0].slot == -1 && !groups[0].created);
    assert(rsx_depth_group_add(groups, 5, &count, table, 16, (rsx_depth_key){0x80000000u, 2560, 2}, 1, 1, 1) == UINT32_MAX);
    assert(rsx_depth_group_add(groups, 8, &count, table, 16, (rsx_depth_key){0, 2560, 2}, 1, 1, 1) == UINT32_MAX);
    assert(rsx_depth_group_add(groups, 8, &count, table, 15, z24, 1, 1, 1) == UINT32_MAX);
    assert(rsx_depth_newer(-1, 0, 0));
    assert(rsx_depth_newer(0, 1, 2));
    assert(!rsx_depth_newer(0, 2, 1));
    assert(!rsx_depth_newer(0, 2, 2));
    assert(rsx_depth_clear_mask(0xf3u, 1) == 1u);
    assert(rsx_depth_clear_mask(2u, 1) == 0u);
    assert(rsx_depth_clear_mask(0xf3u, 2) == 3u);
    puts("D3D12 depth layout regression passed");
    return 0;
}
