/* Model Windows dirty-page reports and successive private job lifetimes.
 * No Windows APIs or title execution are simulated beyond the page set. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_job_watch_clear.h"
#define PAGE 4096u
#define PAGES 67u
#define LS_OFFSET 2112u
#define LS_BYTES 262144u
#define TOTAL (PAGE*PAGES)
static _Alignas(PAGE) uint8_t actual[TOTAL], expected[TOTAL];
static uint8_t image[LS_BYTES];
static unsigned dirty[PAGES];
static uint32_t rng=0x64208983u;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void mark(unsigned at,unsigned n){if(n)for(unsigned i=at/PAGE;i<=(at+n-1)/PAGE;i++)dirty[i]=1;}
static size_t report(void** pages,int disorder){
    size_t n=0;for(unsigned i=0;i<PAGES;i++)if(dirty[i])pages[n++]=actual+i*PAGE;
    if(disorder){for(size_t i=n;i>1;i--){size_t j=next()%i;void* p=pages[i-1];pages[i-1]=pages[j];pages[j]=p;}}
    return n;
}
/* Reference clips each reported page independently. */
static void reference(unsigned offset,unsigned bytes,void* const* pages,size_t count,size_t granularity){
    for(size_t i=0;i<count;i++){
        size_t p=(size_t)((uint8_t*)pages[i]-actual);
        size_t first=p>offset?p:offset,last=p+granularity<offset+bytes?p+granularity:offset+bytes;
        if(first<last)memset(expected+first,0,last-first);
    }
}
int main(void){
    void* pages[PAGES*2];unsigned comparisons=0,lifetimes=0;
    /* Arbitrary clipped intervals, duplicates, gaps and unsorted reports.
     * Bytes outside the requested range, including context/metadata, stay. */
    for(unsigned t=0;t<6000;t++){
        memset(actual,0x5a,sizeof actual);memcpy(expected,actual,sizeof actual);
        unsigned offset=next()%TOTAL,bytes=next()%(TOTAL-offset+1u);
        size_t n=next()%(PAGES*2+1u),granularity=1u+(next()%8192u);
        for(size_t i=0;i<n;i++)pages[i]=actual+next()%(TOTAL-granularity+1u);
        reference(offset,bytes,pages,n,granularity);
        assert(spu_job_watch_clear(actual+offset,bytes,pages,n,granularity));
        assert(!memcmp(actual,expected,sizeof actual));++comparisons;
    }
    /* New allocation: LS is zero. Windows also tracks non-LS writes.
     * After each successful reset, the complete skipped prefix is staged
     * and marked dirty. Later smaller images must clear its old suffix. */
    memset(actual,0,sizeof actual);memset(dirty,0,sizeof dirty);
    for(unsigned i=0;i<LS_BYTES;i++)image[i]=(uint8_t)next();
    for(unsigned t=0;t<4000;t++){
        unsigned prefix=(next()%(LS_BYTES/16)+1)*16;
        if(t%11==0)prefix=LS_BYTES;
        if(t%11==1)prefix=16;
        if(t%13==0)prefix=32768;
        memset(actual,0x7b,LS_OFFSET);mark(0,LS_OFFSET);
        memset(actual+LS_OFFSET+LS_BYTES,0x8d,TOTAL-LS_OFFSET-LS_BYTES);
        mark(LS_OFFSET+LS_BYTES,TOTAL-LS_OFFSET-LS_BYTES);
        size_t n=report(pages,t&1);
        memcpy(expected,actual,sizeof actual);
        memset(expected+LS_OFFSET+prefix,0,LS_BYTES-prefix);
        if(t%19==0){ /* Get/ResetWriteWatch failure: original full suffix reset. */
            memset(actual+LS_OFFSET+prefix,0,LS_BYTES-prefix);
        }else assert(spu_job_watch_clear(actual+LS_OFFSET+prefix,LS_BYTES-prefix,pages,n,PAGE));
        assert(!memcmp(actual,expected,sizeof actual));
        /* reset watch AFTER clearing, BEFORE staging. */
        memset(dirty,0,sizeof dirty);
        memcpy(actual+LS_OFFSET,image,prefix);mark(LS_OFFSET,prefix);
        memcpy(expected+LS_OFFSET,image,prefix);
        assert(!memcmp(actual,expected,sizeof actual));++lifetimes;
        /* Sparse DMA/stores, including writes of zero, across page boundaries. */
        for(unsigned w=0;w<32;w++){
            unsigned p=next()%LS_BYTES,nbytes=1+next()%8192;
            if(nbytes>LS_BYTES-p)nbytes=LS_BYTES-p;
            memset(actual+LS_OFFSET+p,(uint8_t)next(),nbytes);mark(LS_OFFSET+p,nbytes);
        }
    }
    void* bad[]={ (void*)(UINTPTR_MAX-7u) };
    assert(!spu_job_watch_clear(actual,16,bad,1,16));
    assert(!spu_job_watch_clear(actual,16,pages,0,0));
    assert(!spu_job_watch_clear((void*)(UINTPTR_MAX-7u),16,pages,0,PAGE));
    printf("PASS: %u full-buffer range comparisons, %u successive job lifetimes, overflow/fallback guards\n",comparisons,lifetimes);
    return 0;
}
