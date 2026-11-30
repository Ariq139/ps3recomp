#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rsx_texture_watch_shadow.h"
/* Field-compatible synthetic layout computation, independent of cache. */
#define RSX_MAX_TEXTURE_LEVELS 14u
typedef struct { uint32_t fmt, row_bytes, rows, face_bytes; } rsx_tex_layout;
typedef struct { uint32_t w,h,offset; rsx_tex_layout tl; } rsx_tex_level;
static unsigned calls;
static void rsx_texture_layout_pitched(uint32_t fmt,uint32_t w,uint32_t h,uint32_t pitch,rsx_tex_layout* t)
{
    ++calls; t->fmt=fmt; t->row_bytes=w*(1u+(fmt&3u));
    if (pitch>t->row_bytes) t->row_bytes=pitch;
    t->rows=h; t->face_bytes=t->row_bytes*h;
}
static uint32_t rsx_texture_mip_chain(uint32_t fmt,uint32_t w,uint32_t h,uint32_t n,uint32_t pitch,rsx_tex_level* out)
{
    uint32_t off=0,i=0;
    for (;i<(n?n:1u)&&i<RSX_MAX_TEXTURE_LEVELS;++i) {
        out[i].w=w;out[i].h=h;out[i].offset=off;
        rsx_texture_layout_pitched(fmt,w,h,i?0:pitch,&out[i].tl);
        off+=out[i].tl.face_bytes;
        if(w==1&&h==1)return i+1;
        if(w>1)w>>=1;
        if(h>1)h>>=1;
    }
    return i;
}
#include "rsx_tex_layout_cache.h"
typedef struct spu_coh_watch {
    uint32_t line;
    void (*wake)(void*);
    void* opaque;
    struct spu_coh_watch* next;
} spu_coh_watch;
#include "spu_coh_watch_index.h"
static uint32_t rng=0x7c1a35ef;
static uint32_t rnd(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static unsigned events[256], event_count;
static void wake(void* p){assert(event_count<256);events[event_count++]=(unsigned)(uintptr_t)p;}
static void test_watches(void)
{
    spu_coh_watch ws[128]={0}; spu_coh_watch* heads[SPU_COH_WATCH_BUCKETS]={0};
    unsigned serial[128]={0},next=0;
    for(unsigned n=0;n<100000;++n){
        unsigned i=rnd()%128u;
        if(serial[i]){spu_coh_watch_unlink(heads,&ws[i],1);serial[i]=0;assert(!ws[i].next);}
        else {ws[i].line=(rnd()%32u)*128u;ws[i].wake=wake;ws[i].opaque=(void*)(uintptr_t)i;
              serial[i]=++next;spu_coh_watch_link(heads,&ws[i],1);}
        uint32_t line=(rnd()%32u)*128u;
        event_count=0;spu_coh_watch_notify(heads,line,1);
        unsigned expected=0,prev=~0u;
        for(unsigned j=0;j<128;++j)expected+=serial[j]&&ws[j].line==line;
        assert(expected==event_count);
        for(unsigned j=0;j<event_count;++j){unsigned k=events[j];assert(serial[k]&&ws[k].line==line&&serial[k]<prev);prev=serial[k];}
    }
    for(unsigned i=0;i<128;++i)if(serial[i])spu_coh_watch_unlink(heads,&ws[i],1);
    for(unsigned i=0;i<SPU_COH_WATCH_BUCKETS;++i)assert(!heads[i]);
}
static void test_layout(void)
{
    static rsx_tex_layout_cache cache;
    rsx_tex_level scratch[RSX_MAX_TEXTURE_LEVELS],ref[RSX_MAX_TEXTURE_LEVELS];
    for(unsigned i=0;i<100000;++i){
        rsx_tex_layout_key k={rnd()&255u,1u+(rnd()&1023u),1u+(rnd()&1023u),rnd()&4095u,rnd()&15u,rnd()&1u};
        uint32_t n,expected=rsx_tex_layout_compute(k,ref);
        const rsx_tex_level* v=rsx_tex_layout_get(&cache,k,scratch,&n,1);
        assert(n==expected&&!memcmp(v,ref,n*sizeof(*v)));
        unsigned before=calls;
        v=rsx_tex_layout_get(&cache,k,scratch,&n,1);
        assert(calls==before&&n==expected&&!memcmp(v,ref,n*sizeof(*v)));
        v=rsx_tex_layout_get(&cache,k,scratch,&n,0);
        assert(v==scratch&&n==expected&&!memcmp(v,ref,n*sizeof(*v)));
    }
    assert(cache.hits>=100000u);
}
static void test_qualification(void)
{
    rsx_tex_watch_stamp s={0};s.epoch=1;s.ea=4096;s.bytes=4096;
    for(unsigned i=0;i<RSX_TEX_WATCH_QUALIFY;++i){assert(!rsx_tex_watch_try_skip(&s,1,0,RSX_TEX_WATCH_CLEAN));rsx_tex_watch_agree(&s);}
    for(unsigned n=0;n<10000;++n){
        assert(!rsx_tex_watch_try_skip(&s,0,0,RSX_TEX_WATCH_CLEAN));
        assert(!rsx_tex_watch_try_skip(&s,1,1,RSX_TEX_WATCH_CLEAN));
        assert(!rsx_tex_watch_try_skip(&s,1,0,RSX_TEX_WATCH_DIRTY));
        for(unsigned i=0;i<RSX_TEX_WATCH_SKIP_LIMIT;++i)assert(rsx_tex_watch_try_skip(&s,1,0,RSX_TEX_WATCH_CLEAN));
        assert(!rsx_tex_watch_try_skip(&s,1,0,RSX_TEX_WATCH_CLEAN));rsx_tex_watch_agree(&s);
    }
    rsx_tex_watch_clear(&s);assert(!s.epoch&&!s.agreements&&!s.skips);
    assert(!rsx_tex_watch_try_skip(&s,1,0,RSX_TEX_WATCH_UNTRACKED));
}
int main(void){test_watches();test_layout();test_qualification();puts("100000 watch mutations/notifications; 300000 layout comparisons; 10000 qualification/audit cycles passed");return 0;}
