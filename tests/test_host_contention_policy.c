#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#include "../include/ps3emu/ps3_host_sched.h"
#include "../libs/spurs/jq_scheduler_policy.h"

typedef struct JqTask{
    struct JqTask* next;
    unsigned id,tag,queue_slot;
    uint64_t tag_serial,sequence;
    int blocked;
} JqTask;
typedef struct {
    unsigned id,mask;
    const uint64_t* target;
} JqCompletionWaiter;
#define CELL_SPURS_JQ_MAX_QUEUES 32
static int jq_task_runnable(const JqTask* t){return !t->blocked;}
#include "../libs/spurs/jq_dependency_prefix.h"
#include "../libs/spurs/jq_dispatch_heads.h"

static void prefix_tests(void)
{
    JqTask a[40]={{0}};
    uint64_t target[32]={0};
    for(unsigned i=0;i<40;++i){
        a[i].id=i+1;a[i].tag=7;a[i].tag_serial=i+1;
        a[i].queue_slot=1;a[i].sequence=i+2;
        a[i].next=i+1<40?&a[i+1]:NULL;
    }
    JqCompletionWaiter w={.id=2};
    assert(!jq_prefix_matches_waiter(a,&w,1));
    assert(jq_prefix_matches_waiter(a,&w,2));
    w.id=32;assert(jq_prefix_matches_waiter(a,&w,JQ_DEPENDENCY_PREFIX_LIMIT));
    w.id=33;assert(!jq_prefix_matches_waiter(a,&w,JQ_DEPENDENCY_PREFIX_LIMIT));
    w.id=0;w.mask=1u<<7;w.target=target;
    assert(!jq_prefix_matches_waiter(a,&w,32));
    target[7]=1;assert(jq_prefix_matches_waiter(a,&w,32));
    assert(!jq_prefix_matches_waiter(a+1,&w,32)); /* later admission */
    w.mask=1u<<8;assert(!jq_prefix_matches_waiter(a,&w,32));
    /* Real selection primitive preserves blocked heads and oldest credit. */
    JqTask oldest={.id=99,.queue_slot=0,.sequence=1};
    JqDispatchHeads h={0};unsigned credit=1;
    a[0].next=NULL;a[0].blocked=1;
    jq_heads_enqueue(&h,&oldest);jq_heads_enqueue(&h,a);
    jq_heads_refresh(&h,0);jq_heads_refresh(&h,1);
    assert(jq_heads_take_preferred(&h,2,&credit)==&oldest&&credit);
    assert(!jq_heads_take_preferred(&h,2,&credit)&&credit);
    a[0].blocked=0;jq_heads_refresh(&h,1);
    assert(jq_heads_take_preferred(&h,2,&credit)==a&&!credit);
    assert(!jq_heads_take_preferred(&h,2,&credit)&&!credit);
}
int main(void)
{
    uint64_t n=0;
    const char* bad[]={NULL,"","0","-1","+1"," 1","1 ","0x","0x0","0xG",
                       "18446744073709551616","0x10000000000000000"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i)
        assert(!ps3_host_parse_positive(bad[i],UINT64_MAX,&n));
    assert(ps3_host_parse_positive("0xffffffffffffffff",UINT64_MAX,&n)&&n==UINT64_MAX);
    assert(ps3_host_parse_positive("18446744073709551615",UINT64_MAX,&n)&&n==UINT64_MAX);
    assert(ps3_host_parse_positive("010",UINT64_MAX,&n)&&n==10);
    assert(!ps3_host_parse_positive("256",255,&n));
    assert(!ps3_host_parse_positive("1",0,&n));
    assert(ps3_host_parse_positive("0x80",255,&n)&&n==128);
    prefix_tests();
    ps3_host_cpu_window w;
    ps3_host_cpu_window_init(&w,0);
    ps3_host_cpu_window_job(&w,"fixture",0);
    assert(!w.count&&w.wall<0&&w.cpu<0);
    double a=ps3_host_cpu_seconds(),b=ps3_host_wall_seconds();
    volatile unsigned x=0;for(unsigned i=0;i<1000000;++i)x+=i;
    (void)x;
    if(a>=0)assert(ps3_host_cpu_seconds()>=a);
    if(b>=0)assert(ps3_host_wall_seconds()>=b);
    printf("host contention: masks, bounded queue prefix, barrier/credit and clock tests PASS\n");
    return 0;
}
