/* Isolated dirty-range clearing plus next-image copy. No Windows kernel
 * API timing. Use the same page report in both arms; all pages are resident. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../runtime/spu/spu_job_watch_clear.h"
#define PAGE 4096u
#define PAGES 67u
#define LS_OFFSET 2112u
#define LS_BYTES 262144u
#define ROUNDS 12000u
static _Alignas(PAGE) uint8_t storage[PAGES*PAGE];
static uint8_t image[LS_BYTES];
static void* pages[PAGES];
static volatile unsigned sink;
static inline int previous(void* ls,size_t bytes,void* const* list,size_t n)
{
    uintptr_t lo=(uintptr_t)ls,hi=lo+bytes;
    for(size_t i=0;i<n;i++){
        uintptr_t start=(uintptr_t)list[i],end=start+PAGE;
        if(end<start)return 0;
        uintptr_t first=start>lo?start:lo,last=end<hi?end:hi;
        if(first<last)memset((void*)first,0,last-first);
    }
    return 1;
}
static __attribute__((noinline)) unsigned run(unsigned mode,unsigned prefix,size_t count)
{
    unsigned sum=0;uint8_t* ls=storage+LS_OFFSET;
    for(unsigned j=0;j<ROUNDS;j++){
        __asm__ volatile("":::"memory");
        int ok=mode==0?previous(ls,LS_BYTES,pages,count):
            spu_job_watch_clear(ls+prefix,LS_BYTES-prefix,pages,count,PAGE);
        assert(ok);memcpy(ls,image,prefix);sum+=ls[(j*16u)%prefix];
    }
    return sum;
}
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(unsigned mode,unsigned prefix,size_t count,unsigned expect){double t=now();unsigned v=run(mode,prefix,count);double dt=now()-t;assert(v==expect);sink=v;return dt*1e9/ROUNDS;}
int main(void){
    for(unsigned i=0;i<LS_BYTES;i++)image[i]=(uint8_t)(i*31u+(i>>8));
    const unsigned prefixes[]={26592,29408};
    for(unsigned k=0;k<2;k++)for(unsigned pattern=0;pattern<3;pattern++){
        unsigned prefix=prefixes[k];size_t n=0;
        for(unsigned i=0;i<PAGES;i++){
            unsigned image_last=(LS_OFFSET+prefix-1u)/PAGE;
            /* all image/metadata pages, plus a small scattered or dense
             * suffix, or every page. The report includes context writes. */
            if(i<=image_last||i==PAGES-1||pattern==2||
               (pattern==0&&(i==16||i==31||i==48))||
               (pattern==1&&i>=16&&i<40))pages[n++]=storage+i*PAGE;
        }
        unsigned expect=run(0,prefix,n);assert(run(1,prefix,n)==expect);
        for(unsigned r=0;r<7;r++){
            double v[2];for(unsigned t=0;t<2;t++){unsigned m=(r+t)%2;v[m]=bench(m,prefix,n,expect);}
            printf("prefix=%u pattern=%u pages=%zu pair=%u old=%.3f prefix=%.3f ns/job\n",prefix,pattern,n,r,v[0],v[1]);
        }
    }
    return 0;
}
