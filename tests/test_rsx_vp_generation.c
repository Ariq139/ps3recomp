#include "../libs/video/rsx_vp_upload.h"
#include "../libs/video/rsx_vp_bulk.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    uint8_t store[16384]={0}, src[128]={0};
    rsx_vp_generation g={0};
    assert(!rsx_vp_generation_unchanged(&g,0,0,0,16));
    rsx_vp_generation_init(&g,123);
    assert(rsx_vp_generation_unchanged(&g,123,0,0,256));
    uint32_t cursor=0, used=0; int dirty=0;
    assert(rsx_vp_upload_words_tracked(store,sizeof store,&cursor,&used,&dirty,src,32,&g));
    assert(g.revision==0 && used==128 && dirty);
    cursor=0; src[0]=1;
    assert(rsx_vp_upload_words_tracked(store,sizeof store,&cursor,&used,&dirty,src,32,&g));
    assert(g.revision==1 && !rsx_vp_generation_unchanged(&g,123,0,0,16));
    assert(rsx_vp_generation_unchanged(&g,123,0,256,16));
    cursor=0;
    assert(rsx_vp_upload_words_tracked(store,sizeof store,&cursor,&used,&dirty,src,32,&g));
    assert(g.revision==1);
    cursor=252;
    assert(rsx_vp_bulk_ucode_tracked(store,sizeof store,&cursor,&used,&dirty,src,2,&g));
    assert(g.revision==2 && !rsx_vp_generation_unchanged(&g,123,1,256,16));
    assert(rsx_vp_generation_unchanged(&g,123,2,0,512));
    assert(!rsx_vp_generation_unchanged(&g,123,3,0,16));
    rsx_vp_generation_init(&g,124);
    assert(!rsx_vp_generation_unchanged(&g,123,0,0,16));
    g.revision=UINT64_MAX;
    rsx_vp_generation_mark(&g,0,4);
    assert(!g.epoch && !rsx_vp_generation_unchanged(&g,124,0,0,16));
    puts("VP generation tracking passed");
    return 0;
}
