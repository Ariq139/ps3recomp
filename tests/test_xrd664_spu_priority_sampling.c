/* Mocked Windows priority APIs and exact production policy headers. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define THREAD_PRIORITY_ERROR_RETURN 0x7fffffff
#define THREAD_PRIORITY_ABOVE_NORMAL 1
typedef struct {int priority,fail_get,fail_set;unsigned gets,sets;} MockThread;
typedef MockThread* HANDLE;
static int GetThreadPriority(HANDLE h){++h->gets;return h->fail_get?THREAD_PRIORITY_ERROR_RETURN:h->priority;}
static int SetThreadPriority(HANDLE h,int p){++h->sets;if(h->fail_set)return 0;h->priority=p;return 1;}
#include "../libs/spurs/jq_priority_state.h"
#include "../runtime/spu/spu_job_cpu_stride.h"
static void test_priority(void)
{
    JqPriorityState p={0};MockThread t={0};
    for(unsigned i=0;i<100000;++i){
        jq_priority_begin(&p,&t,1);
        assert(jq_priority_apply(&p,&t,0));
        assert(jq_priority_restore(&p,&t));
    }
    assert(!t.gets&&!t.sets);
    /* Mid-job target and subsequent target changes share the same base. */
    jq_priority_begin(&p,&t,1);t.priority=-1;
    assert(jq_priority_apply(&p,&t,1)&&p.boosted&&t.priority==1);
    assert(t.gets==1&&t.sets==1&&p.base==-1);
    assert(jq_priority_apply(&p,&t,1)&&t.sets==1);
    assert(jq_priority_apply(&p,&t,0)&&!p.boosted&&t.priority==-1);
    assert(jq_priority_apply(&p,&t,1)&&t.gets==1&&t.priority==1);
    /* Failed restore retains the base and disables further donation. */
    t.fail_set=1;assert(!jq_priority_apply(&p,&t,0)&&p.boosted);
    assert(!jq_priority_restore(&p,&t)&&p.disabled&&p.boosted);
    t.fail_set=0;assert(jq_priority_restore(&p,&t)&&!p.boosted&&p.disabled&&t.priority==-1);
    assert(jq_priority_apply(&p,&t,1)&&t.priority==-1);
    memset(&p,0,sizeof p);memset(&t,0,sizeof t);
    t.priority=2;jq_priority_begin(&p,&t,1);
    assert(jq_priority_apply(&p,&t,1)&&!p.boosted&&!t.sets&&t.priority==2);
    jq_priority_begin(&p,&t,1);t.fail_get=1;
    assert(jq_priority_apply(&p,&t,1)&&!p.boosted&&!t.sets);
    assert(jq_priority_apply(&p,&t,1)&&t.gets==2);
    t.fail_get=0;t.priority=0;jq_priority_begin(&p,&t,0);assert(t.gets==3);
    t.fail_set=1;assert(!jq_priority_apply(&p,&t,1)&&!p.boosted);
    t.fail_set=0;assert(jq_priority_apply(&p,&t,1)&&p.boosted);
    assert(jq_priority_apply(&p,&t,0)&&t.priority==0&&!p.boosted);
    puts("PASS: 100,000 untargeted jobs avoid priority queries; boost/restore/error transitions");
}
static void test_sampling(void)
{
    spu_job_cpu_stride s={0};unsigned count[2]={0},legacy[2]={0},left=0;
    for(unsigned i=0;i<128000;i++){
        unsigned k=i&1u;
        count[k]+=spu_job_cpu_sample_image(&s,20489-(int)k*6,64);
        legacy[k]+=spu_job_cpu_tick(&left,64);
    }
    assert(count[0]==1000&&count[1]==1000&&legacy[0]==2000&&!legacy[1]);
    memset(&s,0,sizeof s);
    for(unsigned i=0;i<64;++i)assert(spu_job_cpu_sample_image(&s,(int)i-32,8));
    for(unsigned r=1;r<=32;r++)for(unsigned i=0;i<64;i++)
        assert(spu_job_cpu_sample_image(&s,(int)i-32,8)==(r%8==0));
    for(unsigned i=0;i<128;i++)assert(spu_job_cpu_sample_image(&s,20489,8)==(i%8==0));
    assert(!spu_job_cpu_sample_image(&s,20483,0));
    for(unsigned i=0;i<1000;i++)assert(spu_job_cpu_sample_image(&s,(int)i,1));
    puts("PASS: alternating-image sampling, 64 distinct IDs, overflow and every-job mode");
}
int main(void){test_priority();test_sampling();return 0;}
