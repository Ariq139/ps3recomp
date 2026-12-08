#include <stdio.h>
#include <stdlib.h>
#include "../libs/video/rsx_constant_generation_cache.h"
static void check(int ok){if(!ok)abort();}
static uint32_t rng=1729;
static uint32_t next(void){rng=rng*1664525u+1013904223u;return rng;}
#define BYTES RSX_CONSTANT_SNAPSHOT_BYTES
#define BANK RSX_CONSTANT_BANK_BYTES
static unsigned char bank[BYTES],scratch[BYTES],copy[BYTES];
static unsigned char a[8*BYTES],b[8*BYTES];
static rsx_constant_snapshot_cache ref,fast;
static rsx_constant_generation_cache tracker;
static rsx_vp_generation generation;
int main(void)
{
    rsx_vp_generation_init(&generation,1);
    unsigned owner=1,other=2;
    for(unsigned i=0;i<65536;++i) {
        const unsigned slot=i%8u;
        if(!slot)ref.valid=fast.valid=0;
        if(i%7u==0) {
            uint32_t off=next()%(BANK-17u),n=1u+next()%17u;
            for(uint32_t j=0;j<n;++j)bank[off+j]^=(unsigned char)(next()>>24);
            rsx_vp_generation_mark(&generation,off,n);
        }
        if(i%19u==0)bank[BANK+(next()%(BYTES-BANK))]^=1;
        if(i%23u==0)rsx_vp_generation_mark(&generation,next()%BANK,1);
        if(i%4096u==0)rsx_vp_generation_init(&generation,(uint64_t)i+1u);
        /* A copied state retains the old trust token, not the original
         * identity; simulate untracked writes through its independent bank. */
        const int copied=i%11u==0,split=i%13u!=0;
        memcpy(copy,bank,BYTES);
        if(copied)copy[next()%BANK]^=7;
        const unsigned char* src=copied?copy:bank;
        memcpy(scratch,src,BYTES);
        const uint32_t x=rsx_constant_snapshot_record(&ref,src,slot,a);
        const uint32_t y=rsx_constant_generation_record(&tracker,&fast,&generation,
            copied?&other:&owner,&owner,src,scratch,split,slot,b);
        check(x==y && ref.slot==fast.slot && ref.valid==fast.valid);
        check(!memcmp(ref.bytes,fast.bytes,BYTES));
        check(!memcmp(a,b,sizeof(a)));
    }
    check(tracker.hits>0 && tracker.audits>0 && !tracker.failed);
    printf("PASS: 65536 snapshot comparisons, %llu tracked hits, %llu audits\n",
        (unsigned long long)tracker.hits,(unsigned long long)tracker.audits);
    /* Deliberately violate the writer contract at an audit boundary. The
     * audit must catch it before reuse and permanently choose exact checks. */
    fast.valid=0;memset(&tracker,0,sizeof tracker);
    memcpy(scratch,bank,BYTES);
    rsx_constant_generation_record(&tracker,&fast,&generation,&owner,&owner,bank,scratch,1,0,b);
    tracker.checks=63;bank[123]^=1;
    check(rsx_constant_generation_record(&tracker,&fast,&generation,&owner,&owner,bank,scratch,1,1,b)==1);
    check(tracker.failed && !tracker.owner && tracker.audits==1);
    bank[124]^=1;
    check(rsx_constant_generation_record(&tracker,&fast,&generation,&owner,&owner,bank,scratch,1,2,b)==2);
    check(!memcmp(fast.bytes,bank,BANK));
    /* Invalid generation must also use exact comparisons. */
    tracker=(rsx_constant_generation_cache){0};generation.revision=UINT64_MAX;
    rsx_vp_generation_mark(&generation,0,1);check(!generation.epoch);
    bank[125]^=1;
    check(rsx_constant_generation_record(&tracker,&fast,&generation,&owner,&owner,bank,scratch,1,3,b)==3);
    puts("PASS: audit failure and revision overflow fallbacks");
    return 0;
}
