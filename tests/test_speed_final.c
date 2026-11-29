#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_coh_line_index.h"
#include "../runtime/spu/spu_job_reset_plan.h"
#include "../runtime/spu/spu_job_reset_tail.h"
#define SYS_MEM_ALLOC_KIND_MEMORY 1u
typedef struct { int active; uint32_t addr, kind; } sys_mem_alloc_info;
#include "../runtime/syscalls/sys_memory_release_hint.h"

static uint32_t rng=123456789;
static uint32_t rnd(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void line_index(void)
{
    unsigned heads[SPU_COH_LINE_BUCKETS]={0};
    spu_coh_line_node nodes[128]={0};
    uint32_t lines[128]; unsigned n=0;
    for (unsigned t=0;t<40000;++t) {
        unsigned action=rnd()%3;
        if (!n || (n<128 && action==0)) {
            lines[n]=(rnd()%8192)*128u;
            spu_coh_line_link(heads,nodes,n,spu_coh_line_bucket(lines[n]));++n;
        } else if (action==1) {
            unsigned i=rnd()%n;lines[i]=(rnd()%8192)*128u;
            spu_coh_line_link(heads,nodes,i,spu_coh_line_bucket(lines[i]));
        } else {
            unsigned i=rnd()%n;--n;
            spu_coh_line_remove(heads,nodes,i,n);lines[i]=lines[n];
        }
        unsigned seen[128]={0}, visited=0;
        for (unsigned b=0;b<SPU_COH_LINE_BUCKETS;++b) {
            unsigned prev=0;
            for (unsigned j=heads[b];j;j=nodes[j-1].next) {
                assert(j<=n && !seen[j-1]++ && nodes[j-1].prev==prev);
                assert(nodes[j-1].bucket==b+1 && spu_coh_line_bucket(lines[j-1])==b);
                prev=j;++visited;
            }
        }
        assert(visited==n);
        if(n<128) assert(!nodes[n].bucket);
    }
}
static void release_hint(void)
{
    sys_mem_alloc_info a[64]={0};
    for(unsigned t=0;t<10000;++t){
        unsigned i=rnd()%64; a[i]=(sys_mem_alloc_info){(int)(rnd()&1), (rnd()%128)*128, rnd()%3};
        uint32_t addr=(rnd()%128)*128, hint=rnd()%80;
        int expected=-1;
        for(unsigned j=0;j<64;++j) if(a[j].active&&a[j].kind==1&&a[j].addr==addr){expected=(int)j;break;}
        int got=sys_mem_release_slot(a,64,addr,hint);
        if(expected<0)assert(got<0);
        else assert(got>=0&&a[got].active&&a[got].kind==1&&a[got].addr==addr);
    }
}
static uint8_t baseline[SPU_JOB_RESET_LS],fast[SPU_JOB_RESET_LS];
static void tail(void)
{
    for(unsigned t=0;t<200;++t){
        uint32_t bin=128+rnd()%32768,ds=t&1?128:256;
        spu_job_reset_plan p={0};assert(spu_job_reset_append(&p,0,bin));
        assert(spu_job_reset_add_tail(&p,ds));
        memset(baseline,0,sizeof(baseline));memset(fast,0xA5,sizeof(fast));
        spu_job_reset_clear(fast,&p);
        for(unsigned i=0;i<p.count;++i){uint32_t start=p.ranges[i].begin,size=p.ranges[i].end-start;memset(baseline+start,0x5A,size);memset(fast+start,0x5A,size);}
        assert(!memcmp(baseline,fast,sizeof(fast)));
        assert(!spu_job_reset_add_tail(&p,ds));
    }
    spu_job_reset_plan p={0};assert(!spu_job_reset_add_tail(&p,128));
    assert(spu_job_reset_append(&p,0,128));assert(!spu_job_reset_add_tail(&p,64));
}
int main(void){line_index();release_hint();tail();puts("final speed helper checks passed");return 0;}
