#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../include/ps3emu/ps3_host_balance_policy.h"
int main(void){
    ps3_host_cpu a[]={{0,5,0,1,1,0},{1,7,0,1,1,0},{2,5,0,1,1,0},{3,9,1,0,1,0}};
    unsigned w[4]={4,0,0,0};
    ps3_host_role r={4,1,~0u,15};
    assert(ps3_host_pick_cpu(a,4,w,r,-1,0,0)==1);
    w[1]=4;
    assert(ps3_host_pick_cpu(a,4,w,r,-1,0,0)==3);
    r.allowed=5;assert(ps3_host_pick_cpu(a,4,w,r,-1,0,0)==2);
    a[2].eligible=0;assert(ps3_host_pick_cpu(a,4,w,r,-1,0,0)==0);
    r.allowed=0;assert(ps3_host_pick_cpu(a,4,w,r,-1,0,0)==-1);
    r.allowed=15;a[2].eligible=1;w[0]=w[1]=0;
    a[0].load=a[2].load=100;a[1].load=0;
    assert(ps3_host_pick_cpu(a,4,w,r,0,1,100)==1);
    a[0].load=a[2].load=10;
    assert(ps3_host_pick_cpu(a,4,w,r,0,1,100)==0);
    assert(ps3_host_extra_capacity(8,4,1)==3);
    assert(!ps3_host_extra_capacity(4,4,1));
    assert(ps3_host_adaptive_capacity(5,75)==2);
    assert(!ps3_host_adaptive_capacity(5,90));
    puts("host balance topology, SMT, restrictions, load hysteresis and budget PASS");
}
