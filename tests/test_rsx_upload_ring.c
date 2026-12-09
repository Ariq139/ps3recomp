#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../libs/video/rsx_upload_ring.h"
static rsx_upload_ring ring;
#define CAP 8192u
typedef struct {uint64_t offset,size,fence;} Live;
static Live live[CAP/512u+1u];
static unsigned n;
static uint32_t seed=0x3254678u;
static uint32_t rnd(void){seed=1664525u*seed+1013904223u;return seed;}
static void collect(uint64_t done){
    rsx_upload_ring_collect(&ring,done);
    unsigned w=0;
    for(unsigned i=0;i<n;i++)if(!live[i].fence||live[i].fence>done)live[w++]=live[i];
    n=w;
    assert(ring.count==n);
}
static void seal(uint64_t fence){
    assert(rsx_upload_ring_seal(&ring,fence));
    for(unsigned i=0;i<n;i++)if(!live[i].fence)live[i].fence=fence;
}
static int take(uint64_t size){
    uint64_t offset=~UINT64_C(0);
    if(!rsx_upload_ring_take(&ring,CAP,size,&offset))return 0;
    assert(size&&offset%512u==0&&offset+size<=CAP);
    for(unsigned i=0;i<n;i++)
        assert(offset+size<=live[i].offset||live[i].offset+live[i].size<=offset);
    assert(n<sizeof(live)/sizeof(*live));
    live[n++]=(Live){offset,size,0};
    return 1;
}
int main(void){
    assert(take(8192));collect(UINT64_MAX);assert(!take(1));
    seal(1);collect(0);assert(!take(512));collect(1);assert(take(4097));
    seal(2);assert(!take(4096));assert(take(512));
    assert(!rsx_upload_ring_seal(&ring,2));collect(2);assert(n==1);
    seal(3);collect(3);assert(!n);
    uint64_t submitted=3,done=3;
    for(unsigned i=0;i<200000;i++){
        switch(rnd()%5u){
            case 0: seal(++submitted);break;
            case 1: if(done<submitted)done+=1u+rnd()%(submitted-done);
                    collect(done);break;
            default: (void)take(1u+rnd()%4096u);break;
        }
        assert(ring.tail>=ring.head&&ring.tail-ring.head<=CAP);
    }
    seal(++submitted);collect(submitted);assert(!n&&!ring.count);
    uint64_t o;
    assert(!rsx_upload_ring_take(&ring,1000,1,&o));
    assert(!rsx_upload_ring_take(&ring,CAP,0,&o));
    assert(!rsx_upload_ring_take(&ring,CAP,CAP+1,&o));
    assert(!rsx_upload_ring_take(&ring,CAP,1,NULL));
    puts("fence-retired upload ring: 200000 allocations/retirements, wrap, pending and overlap PASS");
}
