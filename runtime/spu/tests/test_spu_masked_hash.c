#include "../spu_masked_hash.h"
#include <assert.h>
#include <stdio.h>
static uint64_t reference(const uint8_t* p,size_t n,size_t off,size_t len){
    uint64_t h=SPU_MASKED_HASH_SEED;
    for(size_t i=0;i<n;++i) h=(h^((i-off<len)?0:p[i]))*SPU_MASKED_HASH_PRIME;
    return h;
}
int main(void){
    uint8_t p[2048];
    uint32_t r=17;
    for(unsigned trial=0;trial<2000;++trial){
        for(size_t i=0;i<sizeof(p);++i){r=r*1664525u+1013904223u;p[i]=(uint8_t)(r>>24);}
        spu_masked_hash_cache c={0};
        size_t n=r%sizeof(p)+1;
        for(unsigned i=0;i<30;++i){
            r=r*1664525u+1013904223u;size_t off=r%(n+1);
            r=r*1664525u+1013904223u;size_t len=r%(n-off+1);
            assert(spu_masked_hash_get(&c,p,n,off,len)==reference(p,n,off,len));
            assert(spu_masked_hash_get(&c,p,n,off,len)==reference(p,n,off,len));
        }
        assert(spu_masked_hash(p,n,0,n)==reference(p,n,0,n));
    }
    puts("PASS masked hash");
}
