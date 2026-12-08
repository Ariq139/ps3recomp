#include "../rsx_texture_snapshot.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    uint8_t src[8192];
    memset(src, 0x5a, sizeof(src));
    rsx_tex_snapshot a = {0}, b = {0};
    size_t total = 0;
    assert(rsx_tex_mode(0, 0) == RSX_TEX_CACHE_SPARSE);
    assert(rsx_tex_mode(0, 1) == RSX_TEX_CACHE_EXACT);
    assert(rsx_tex_mode(1, 0) == RSX_TEX_CACHE_BYPASS);
    assert(rsx_tex_mode(1, 1) == RSX_TEX_CACHE_BYPASS);
    assert(rsx_tex_snapshot_span(0xfffffffcu, 4, 4, 1));
    assert(!rsx_tex_snapshot_span(0xfffffffcu, 5, 5, 1));
    assert(!rsx_tex_snapshot_span(0, 0, 1, 1));
    assert(!rsx_tex_snapshot_span(0, 16, 15, 6));
    assert(!rsx_tex_snapshot_span(0, 16, 16, 2));
    assert(!rsx_tex_snapshot_span(0, 1, UINT32_MAX, 6));
    assert(rsx_tex_snapshot_capture(&a, &total, sizeof(src), src, 8192, 8192, 1));
    assert(total == sizeof(src));
    assert(rsx_tex_snapshot_matches(&a, src, 8192, 8192, 1));
    /* The legacy sparse checksum steps by 8 bytes here, reading 4. Every
     * unsampled byte and the trailing byte must invalidate exact reuse. */
    for (size_t i = 0; i < sizeof(src); ++i) {
        src[i] ^= 0xff;
        assert(!rsx_tex_snapshot_matches(&a, src, 8192, 8192, 1));
        src[i] ^= 0xff;
    }
    assert(!rsx_tex_snapshot_capture(&b, &total, sizeof(src), src, 16, 16, 1));
    assert(!b.bytes && total == sizeof(src));
    rsx_tex_snapshot_release(&a, &total);
    assert(total == 0);
    assert(rsx_tex_snapshot_capture(&a, &total, 60, src, 10, 32, 6));
    assert(total == 60);
    src[10] ^= 0xff; /* unused mip/padding gap */
    assert(rsx_tex_snapshot_matches(&a, src, 10, 32, 6));
    for (unsigned f = 0; f < 6; ++f) {
        src[f * 32 + 9] ^= 0xff;
        assert(!rsx_tex_snapshot_matches(&a, src, 10, 32, 6));
        src[f * 32 + 9] ^= 0xff;
    }
    assert(!rsx_tex_snapshot_matches(&a, src, 10, 33, 6));
    assert(!rsx_tex_snapshot_capture(&a, &total, 59, src, 10, 32, 6));
    assert(!a.bytes && total == 0);
    assert(!rsx_tex_snapshot_matches(&a, src, 10, 32, 6));
    rsx_tex_snapshot_release(&a, &total);
    rsx_tex_snapshot_release(&b, &total);
    assert(rsx_tex_snapshot_capture_mode(&a,&total,8192,src,4096,4096,1,1));
    uint8_t* backing=a.bytes;
    rsx_tex_snapshot_invalidate(&a);
    assert(total==4096 && a.capacity==4096 && !a.size);
    assert(!rsx_tex_snapshot_matches(&a,src,4096,4096,1));
    src[0]^=1;
    assert(rsx_tex_snapshot_capture_mode(&a,&total,8192,src,4096,4096,1,1));
    assert(a.bytes==backing && total==4096 && a.size==4096);
    assert(rsx_tex_snapshot_matches(&a,src,4096,4096,1));
    assert(rsx_tex_snapshot_capture_mode(&a,&total,8192,src,3000,3000,1,1));
    assert(a.bytes==backing && total==4096 && a.size==3000);
    assert(!rsx_tex_snapshot_capture_mode(&a,&total,8192,NULL,3000,3000,1,1));
    assert(!a.bytes && !a.size && !total);
    puts("texture snapshot regression passed");
    return 0;
}
