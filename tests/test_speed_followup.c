#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../libs/video/rsx_index_prepare.h"
/* Match the production source mapping contract. */
static uint32_t rsx_raw_vertex_source(uint32_t p, uint32_t output, int flat)
{
    if (flat) output = output - output % 3 + (output % 3 + 2) % 3;
    if (p == 0) return output;
    if (p == 1) {
        static const uint32_t corners[6] = {0,1,2,0,2,3};
        return (output/6)*4 + corners[output%6];
    }
    uint32_t triangle=output/3, corner=output%3;
    if (p == 2) return corner ? triangle+corner : 0;
    return triangle+((triangle&1)&&corner ? 3-corner : corner);
}
#include "../libs/video/rsx_primitive_expand.h"
#include "../runtime/spu/spu_stage_copy_plan.h"
static unsigned decodes;
typedef struct {uint32_t word, target;} spu_ins;
static void spu_decode1(uint32_t word, uint32_t pc, spu_ins* out)
{
    ++decodes; out->word=word; out->target=pc+word;
}
#include "../runtime/spu/spu_decode_cache.h"
typedef struct {uint32_t size, refs, slot;} JqImage;
#include "../libs/spurs/jq_image_directory.h"

static void decode(void)
{
    spu_decode_cache_entry cache[SPU_DECODE_CACHE_SIZE]={0};
    spu_ins a;
    spu_decode_cached(cache,0,0,&a); assert(decodes==1 && a.target==0);
    spu_decode_cached(cache,0,0,&a); assert(decodes==1);
    spu_decode_cached(cache,42,0,&a); assert(decodes==2 && a.word==42);
    spu_decode_cached(cache,42,2048,&a); assert(decodes==3 && a.target==2090);
    spu_decode_cached(cache,42,0,&a); assert(decodes==4 && a.target==42);
    spu_decode_cached(NULL,42,0,&a); assert(decodes==5);
}
static void directory(void)
{
    JqImage* slots[64]={0};
    JqImage a={65536,1,0}, b={32,1,0}, large={65537,1,1};
    assert(!jq_directory_publish(slots,&a,0));
    assert(!jq_directory_drop(slots,&a,1,0) && !a.refs && slots[0]==&a);
    ++a.refs; assert(!jq_directory_drop(slots,&a,1,0));
    assert(jq_directory_publish(slots,&b,0)==&a && slots[0]==&b);
    ++b.refs; assert(!jq_directory_publish(slots,&a,1) && slots[0]==&b);
    assert(!jq_directory_detach(slots,0));
    assert(!jq_directory_drop(slots,&b,1,0));
    assert(jq_directory_drop(slots,&b,1,0));
    assert(!jq_directory_publish(slots,&large,0));
    assert(jq_directory_drop(slots,&large,1,0) && !slots[1]);
    a.refs=1; assert(!jq_directory_publish(slots,&a,0));
    assert(jq_directory_drop(slots,&a,1,1) && !slots[0]);
    a.refs=1; assert(!jq_directory_publish(slots,&a,0));
    assert(jq_directory_drop(slots,&a,0,0) && !slots[0]);
}
static void expand(void)
{
    uint32_t a[604],b[604];
    for (unsigned p=0;p<4;++p) for (int flat=0;flat<2;++flat)
        for (uint32_t n=3;n<=600;n+=3) {
            a[0]=b[0]=a[n+1]=b[n+1]=0xDEADBEEF;
            rsx_expand_sources(a+1,n,0xFFFFFFE0,p,flat,0);
            rsx_expand_sources(b+1,n,0xFFFFFFE0,p,flat,1);
            assert(!memcmp(a,b,(n+2)*sizeof(*a)) && b[0]==0xDEADBEEF && b[n+1]==0xDEADBEEF);
        }
}
static uint8_t ls[SPU_STAGE_LS], oracle[SPU_STAGE_LS], guest[65536];
static void be32(uint8_t* p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static void entry(uint8_t* d,unsigned i,uint32_t size,uint32_t ea){be32(d+48+8*i,size);be32(d+52+8*i,ea);}
static void staging(void)
{
    for (unsigned trial=0;trial<200;++trial) {
        uint8_t d[256]={0};
        uint32_t size=16*(1+trial%128), gap=17+trial%31;
        entry(d,0,size,128);entry(d,1,size,128+size);entry(d,2,0,1);
        entry(d,3,gap,8192);entry(d,4,16,8192+gap);
        entry(d,5,1024,16384);entry(d,6,1024,17408);
        for (size_t i=0;i<sizeof(guest);++i) guest[i]=(uint8_t)(i*37+trial);
        memset(ls,0xA5,sizeof(ls));memset(oracle,0xA5,sizeof(oracle));
        spu_stage_plan p;
        assert(spu_stage_make(&p,d,256,5,2,4096,32768));
        assert(p.copies==6 && p.n<6 && p.cache_ls[0]==32768 && p.cache_ls[1]==33792 && p.cache_end==34816);
        uint32_t pos=4096;
        memcpy(oracle+32768,guest+16384,1024);memcpy(oracle+33792,guest+17408,1024);
        memcpy(oracle+pos,guest+128,size);pos+=size;
        memcpy(oracle+pos,guest+128+size,size);pos+=size;
        memcpy(oracle+pos,guest+8192,gap);pos+=(gap+15)&~15u;
        memcpy(oracle+pos,guest+8192+gap,16);pos+=16;
        assert(p.io_end==pos);
        spu_stage_execute(&p,ls,guest);assert(!memcmp(ls,oracle,sizeof(ls)));
        assert(!spu_stage_make(&p,d,128,11,2,4096,32768));
        assert(!spu_stage_make(&p,d,256,5,2,4096,4097));
        entry(d,5,1024,UINT32_MAX);assert(!spu_stage_make(&p,d,256,5,2,4096,32768));
    }
}
int main(void){decode();directory();expand();staging();puts("four speed helper regressions passed");return 0;}
