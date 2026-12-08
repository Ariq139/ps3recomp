#include "../spu_job_plan_cache.h"
#include <assert.h>
#include <stdio.h>

static void be32(uint8_t* p, uint32_t n) {
    p[0]=(uint8_t)(n>>24);p[1]=(uint8_t)(n>>16);p[2]=(uint8_t)(n>>8);p[3]=(uint8_t)n;
}
int main(void) {
    spu_job_plan_cache cache={0};
    uint8_t desc[256]={0};
    be32(desc+48,8192);be32(desc+52,0x10000);
    be32(desc+56,8192);be32(desc+60,0x12000);
    for (unsigned i=0;i<1000;++i) {
        spu_job_reset_plan a={0},b={0};
        spu_stage_plan c,d;
        uint32_t size=(i&1)?128:256, io=(i%7==0)?8192:16384;
        if (i%11==0) be32(desc+60,0x12000+(i&0xFF)*16u);
        int x=spu_job_reset_make(&a,desc,size,1024,io,0,8192,0,2,0);
        int y=spu_job_reset_cached(&cache,&b,desc,size,1024,io,0,8192,0,2,0);
        assert(x==y && !memcmp(&a,&b,sizeof(a)));
        x=spu_stage_make(&c,desc,size,2,0,1024,1024+io);
        y=spu_stage_cached(&cache,&d,desc,size,2,0,1024,1024+io);
        assert(x==y && !memcmp(&c,&d,sizeof(c)));
    }
    unsigned before=cache.stage_next;
    spu_stage_plan p;
    spu_stage_cached(&cache,&p,desc,128,2,0,1024,17408);
    unsigned after=cache.stage_next;
    spu_stage_cached(&cache,&p,desc,128,2,0,1024,17408);
    assert(cache.stage_next==after && after<=before+1);
    /* A changed job ID/header or nonzero source EA is not reset geometry. */
    memset(&cache,0,sizeof cache);
    spu_job_reset_plan a={0},b={0};
    be32(desc+48,8192);be32(desc+52,0x10000);
    be32(desc+56,8192);be32(desc+60,0x12000);
    assert(spu_job_reset_cached(&cache,&a,desc,128,1024,16384,0,8192,0,2,0));
    desc[0]^=0xff;be32(desc+52,0x80000);
    assert(spu_job_reset_cached(&cache,&b,desc,128,1024,16384,0,8192,0,2,0));
    assert(cache.reset_next==1 && !memcmp(&a,&b,sizeof a));
    /* Zero and wrap change validity and may not reuse that plan. */
    be32(desc+52,0xfffffff0u);
    assert(!spu_job_reset_cached(&cache,&b,desc,128,1024,16384,0,8192,0,2,0));
    assert(cache.reset_next==2);
    be32(desc+52,0);
    assert(!spu_job_reset_cached(&cache,&b,desc,128,1024,16384,0,8192,0,2,0));
    assert(cache.reset_next==3);
    be32(desc+52,0x10000);
    assert(spu_stage_cached(&cache,&p,desc,128,2,0,1024,17408));
    before=cache.stage_next;desc[5]^=0xff;desc[127]^=0xff;
    assert(spu_stage_cached(&cache,&p,desc,128,2,0,1024,17408));
    assert(cache.stage_next==before);
    be32(desc+52,0x20000);
    assert(!spu_stage_cached(&cache,&p,desc,128,2,0,1024,17408));
    assert(cache.stage_next==before+1);
    puts("PASS job plan cache");
}
