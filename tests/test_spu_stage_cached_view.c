/* Borrowed staging plans: exact keys, rejected lists, fresh payloads and
 * execution against independent cache-then-input copies. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_job_plan_cache.h"

#define GUEST_BYTES 65536u
static uint8_t guest[GUEST_BYTES], expected[SPU_STAGE_LS], actual[SPU_STAGE_LS];
static uint32_t rng=0x639e412bu;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void be32(uint8_t* p,uint32_t v){p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
static uint32_t get32(const uint8_t* p){uint32_t v=0;for(unsigned i=0;i<4;i++)v=v*256+p[i];return v;}
static void entry(uint8_t* d,unsigned i,uint32_t sz,uint32_t ea){be32(d+48+8*i,sz);be32(d+52+8*i,ea);}

typedef struct {uint32_t cache_ls[4],cache_end,io_end,copies;} layout;
/* Reference validates the unmerged geometry and can execute the original
 * order, with each source EA read from the current descriptor. */
static int reference(layout* r,const uint8_t* d,uint32_t size,uint32_t nd,uint32_t nc,
                     uint32_t io,uint32_t cache,uint8_t* ls)
{
    memset(r,0,sizeof(*r));
    if(!d||(size!=128&&size!=256)||nc>4||(uint64_t)nd+nc>(size-48u)/8u||!io||io>cache||cache>SPU_STAGE_LS)return 0;
    for(unsigned pass=0;pass<2;pass++){
        uint64_t pos=pass?io:cache,limit=pass?cache:SPU_STAGE_LS,align=pass?16:1024;
        for(uint32_t j=0;j<(pass?nd:nc);j++){
            unsigned i=pass?j:nd+j;
            uint32_t sz=get32(d+48+8*i),ea=get32(d+52+8*i);
            if(pass)sz&=0x7fffu;
            if(!sz||!ea)continue;
            if((uint64_t)ea+sz>UINT64_C(0x100000000)||pos+sz>SPU_STAGE_LS)return 0;
            uint64_t end=pos+((sz+align-1)/align)*align;
            if(end>limit)return 0;
            if(!pass)r->cache_ls[j]=(uint32_t)pos;
            if(ls){assert((uint64_t)ea+sz<=GUEST_BYTES);memcpy(ls+pos,guest+ea,sz);}
            ++r->copies;pos=end;
        }
        if(pass)r->io_end=(uint32_t)pos;else r->cache_end=(uint32_t)pos;
    }
    return 1;
}
static unsigned hits,misses,accepted,rejected,executed,unmerged,merged;
static void check(spu_job_plan_cache* c,const uint8_t* d,uint32_t size,uint32_t nd,uint32_t nc,
                  uint32_t io,uint32_t cache,int execute)
{
    layout r;int ok=reference(&r,d,size,nd,nc,io,cache,NULL);
    unsigned before=c->stage_next;
    const spu_stage_plan* p=spu_stage_cached_view(c,d,size,nd,nc,io,cache);
    assert((p!=NULL)==ok);
    if(c->stage_next==before)++hits;else ++misses;
    if(p){
        ++accepted;assert(p->copies==r.copies);assert(p->n<=r.copies);
        assert(!memcmp(p->cache_ls,r.cache_ls,sizeof(r.cache_ls)));
        assert(p->cache_end==r.cache_end&&p->io_end==r.io_end);
        if(p->n==p->copies)++unmerged;else ++merged;
        if(execute){
            memset(expected,0x5a,sizeof expected);memset(actual,0x5a,sizeof actual);
            for(unsigned i=0;i<sizeof guest;i++)guest[i]=(uint8_t)next();
            assert(reference(&r,d,size,nd,nc,io,cache,expected));
            spu_stage_execute(p,actual,guest);
            assert(!memcmp(expected,actual,sizeof expected));++executed;
        }
    }else ++rejected;
    /* Historical API reports a merge, not simply a valid plan. */
    spu_stage_plan old,copy;
    int want=spu_stage_make(&old,d,size,nd,nc,io,cache);
    int got=spu_stage_cached(c,&copy,d,size,nd,nc,io,cache);
    assert(want==got&&!memcmp(&old,&copy,sizeof(old)));
}
int main(void)
{
    spu_job_plan_cache c={0};uint8_t d[256]={0};
    assert(!spu_stage_cached_view(NULL,d,128,0,0,1024,1024));
    check(&c,NULL,128,0,0,1024,1024,0);
    check(&c,d,64,0,0,1024,1024,0);
    check(&c,d,128,0,0,1024,1024,1); /* valid empty list */
    entry(d,0,32,4096);entry(d,1,16,8192);entry(d,2,31,12288);
    check(&c,d,128,2,1,1024,4096,1); /* valid unmerged */
    unsigned n=c.stage_next;d[0]^=0xff;d[127]^=0xff;
    check(&c,d,128,2,1,1024,4096,1);assert(c.stage_next==n);
    entry(d,1,16,4128);check(&c,d,128,2,1,1024,4096,1); /* merged */
    entry(d,0,32,UINT32_MAX-15u);check(&c,d,128,2,1,1024,4096,0); /* EA wrap */
    check(&c,d,128,2,1,1024,4096,0); /* cached rejection */
    entry(d,0,32,4096);check(&c,d,128,2,1,1024,1040,0); /* IO limit */
    check(&c,d,128,2,1,1024,SPU_STAGE_LS-16,0); /* cache limit */
    check(&c,d,128,11,0,1024,4096,0); /* truncated */
    check(&c,d,256,0,5,1024,4096,0);
    check(&c,d,256,0,0,0,4096,0);
    check(&c,d,256,0,0,8192,4096,0);
    for(unsigned trial=0;trial<100000;trial++){
        uint32_t size=trial&1?128:256,slots=(size-48)/8;
        uint32_t nc=next()%5,nd=next()%(slots-nc+1),io=1024,cache=32768;
        for(unsigned i=0;i<nd+nc;i++){
            uint32_t sz=next()%513,ea=1024+next()%32768;
            if(next()%8==0)ea=0;
            if(next()%8==0)sz=0;
            if(i<nd)sz|=next()&0xffff8000u;
            entry(d,i,sz,ea);
        }
        if(trial%7==0)cache=io+16;
        if(trial%11==0)cache=SPU_STAGE_LS-16;
        if(trial%13==0&&nd+nc)entry(d,0,1024,0xfffffff0u);
        if(trial%17==0)nd=slots+1;
        check(&c,d,size,nd,nc,io,cache,trial%100==0);
        check(&c,d,size,nd,nc,io,cache,0);
    }
    printf("PASS: %u accepted (%u unmerged, %u merged), %u rejected, %u cache hits, %u misses, %u full-LS executions\n",accepted,unmerged,merged,rejected,hits,misses,executed);
    return 0;
}
