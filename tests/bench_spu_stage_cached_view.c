/* POSIX microbenchmark: actual copy loops, no job execution or reset. */
#define _POSIX_C_SOURCE 200809L
#define main differential_main
#include "test_spu_stage_cached_view.c"
#undef main
#include <time.h>
#define COUNT 1024u
#define ROUNDS 128u
static uint8_t descriptors[COUNT][256];
static volatile uint32_t sink;
/* Original cache semantics: scan slots from zero, copy full plan,
 * report only merged plans. The planner's public API is unchanged. */
static inline int previous_cached(spu_job_plan_cache* c,spu_stage_plan* p,const uint8_t* d,uint32_t nd,uint32_t nc,uint32_t io,uint32_t cache)
{
    const uint32_t args[8]={nd,nc,io,cache,0,0,0,0};
    for(unsigned i=0;i<SPU_JOB_PLAN_SLOTS;i++){
        const spu_stage_cached_entry* e=&c->stage[i];
        if(spu_job_plan_stage_match(&e->key,d,256,args)){*p=e->plan;return e->result;}
    }
    const int ok=spu_stage_make(p,d,256,nd,nc,io,cache);
    spu_stage_cached_entry* e=&c->stage[c->stage_next++%SPU_JOB_PLAN_SLOTS];
    spu_job_plan_key_set(&e->key,d,256,args);e->plan=*p;e->result=ok;return ok;
}
/* Valid benchmark descriptors stay entirely within the snapshot and guest
 * buffer. This is the original uncoalesced copy/order/layout arithmetic. */
static inline uint32_t direct(const uint8_t* d,uint32_t nd,uint32_t nc,uint32_t io,uint32_t cache)
{
    uint32_t p=cache,q=io,out=0;
    for(uint32_t i=0;i<nc;i++){
        const uint8_t* e=d+48+8*(nd+i);uint32_t sz=spu_stage_be32(e),ea=spu_stage_be32(e+4);
        if(!sz||!ea)continue;
        if(p+sz>SPU_STAGE_LS)break;
        out+=p;memcpy(actual+p,guest+ea,sz);p+=(sz+1023u)&~1023u;
    }
    for(uint32_t i=0;i<nd;i++){
        const uint8_t* e=d+48+8*i;uint32_t sz=spu_stage_be32(e)&0x7fffu,ea=spu_stage_be32(e+4);
        if(!sz||!ea)continue;
        if(!io||q+sz>SPU_STAGE_LS)break;
        memcpy(actual+q,guest+ea,sz);q+=(sz+15u)&~15u;
    }
    return out+p+q;
}
static inline uint32_t execute(const spu_stage_plan* p){
    spu_stage_execute(p,actual,guest);
    return p->cache_ls[0]+p->cache_ls[1]+p->cache_ls[2]+p->cache_ls[3]+p->cache_end+p->io_end;
}
static __attribute__((noinline)) uint32_t run(unsigned mode,unsigned mask,unsigned nd,unsigned nc)
{
    spu_job_plan_cache c={0};uint32_t sum=0;
    for(unsigned j=0;j<ROUNDS;j++){
        __asm__ volatile("":::"memory");
        for(unsigned i=0;i<COUNT;i++){
            const uint8_t* d=descriptors[i&mask];
            const spu_stage_plan* p=NULL;spu_stage_plan temp;
            if(mode==1){if(previous_cached(&c,&temp,d,nd,nc,1024,32768))p=&temp;}
            else if(mode==2)p=spu_stage_cached_view(&c,d,256,nd,nc,1024,32768);
            sum+=p?execute(p):direct(d,nd,nc,1024,32768);
            sum+=actual[1024];
        }
    }
    return sum;
}
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(unsigned mode,unsigned mask,unsigned nd,unsigned nc,uint32_t expected_sum){
    double t=now();uint32_t r=run(mode,mask,nd,nc);double dt=now()-t;assert(r==expected_sum);sink=r;return dt*1e9/(COUNT*(double)ROUNDS);
}
int main(void){
    for(unsigned i=0;i<sizeof guest;i++)guest[i]=(uint8_t)next();
    for(unsigned i=0;i<COUNT;i++)for(unsigned j=0;j<14;j++)entry(descriptors[i],j,16+16*(j%4),1024+32*i+256*j);
    const unsigned masks[]={0,3,1023};const unsigned nds[]={1,4,12};
    for(unsigned s=0;s<3;s++)for(unsigned k=0;k<3;k++){
        unsigned nd=nds[k],nc=k?2:0,mask=masks[s];uint32_t want=run(0,mask,nd,nc);
        for(unsigned r=0;r<7;r++){
            double v[3];for(unsigned t=0;t<3;t++){unsigned m=(r+t)%3;v[m]=bench(m,mask,nd,nc,want);}
            printf("keys=%u dma=%u cache=%u pair=%u direct=%.3f previous=%.3f new=%.3f ns/job\n",mask+1,nd,nc,r,v[0],v[1],v[2]);
        }
    }
    return 0;
}
