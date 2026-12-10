/* Snapshot span selection, exact unaligned BE entries, original live
 * fallback selection on malformed/truncated/wrapped descriptors. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../runtime/spu/spu_stage_copy_plan.h"
static uint32_t rng=0x3210a96fu;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static uint32_t ref32(const uint8_t* p){uint32_t v=0;for(unsigned i=0;i<4;i++)v=(v<<8)|p[i];return v;}
int main(void){
    uint8_t storage[257];uint8_t* d=storage+1;unsigned valid=0,invalid=0,entries=0;
    for(unsigned trial=0;trial<100000;trial++){
        uint32_t sizes[]={64,128,256,1024};uint32_t size=sizes[next()%4],ea=next(),nd=next()%32,nc=next()%7;
        if(trial%5==0)ea=UINT32_MAX-(next()%256);
        const uint8_t* desc=trial%13==0?NULL:d;
        const int ok=desc&&(size==128||size==256)&&nc<=4&&nd+nc<=(size-48u)/8u&&(uint64_t)ea+size<=UINT64_C(0x100000000);
        const uint8_t* list=spu_stage_snapshot_list(desc,ea,size,nd,nc);
        assert((list!=NULL)==ok);
        if(!list){++invalid;continue;}
        ++valid;assert(list==d+48);
        for(unsigned i=0;i<size;i++)d[i]=(uint8_t)next();
        for(unsigned j=0;j<nd+nc;j++){
            const uint8_t* p=list+8*j;
            assert(spu_stage_snapshot_entry(p)==((uint64_t)ref32(p)<<32|ref32(p+4)));++entries;
        }
    }
    assert(spu_stage_snapshot_list(d,UINT32_MAX-127u,128,10,0)==d+48);
    assert(!spu_stage_snapshot_list(d,UINT32_MAX-126u,128,10,0));
    assert(!spu_stage_snapshot_list(d,1,256,UINT32_MAX,4));
    printf("PASS: %u valid spans, %u rejected spans, %u BE entries\n",valid,invalid,entries);
    return 0;
}
