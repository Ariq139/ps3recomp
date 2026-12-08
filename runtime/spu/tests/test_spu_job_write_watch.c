#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "../spu_job_context_cache.h"
static void check(int ok){if(!ok)abort();}
int main(void)
{
    if(_putenv("SPU_JOB_RESET_WRITE_WATCH=1")!=0)return 77;
    uint8_t* p=(uint8_t*)job_context_take(0x50000u);
    check(p!=NULL);
    uint8_t* ls=p+113u;
    const size_t bytes=0x40000u;
    if(!job_context_clear_watched_ls(p,ls,bytes)){
        job_context_put(p);puts("SKIP: Windows write-watch allocation unavailable");return 77;
    }
    job_context_reset_watch(p);
    for(unsigned trial=0;trial<128;++trial) {
        p[112]=0xa5;p[113u+bytes]=0x5a;
        memset(ls+(trial*4093u)%(bytes-8192u),0xff,8192u);
        ls[0]=0x1f;ls[bytes-1u]=0x1e;
        check(job_context_clear_watched_ls(p,ls,bytes));
        for(size_t i=0;i<bytes;++i)check(ls[i]==0);
        check(p[112]==0xa5 && p[113u+bytes]==0x5a);
        job_context_reset_watch(p);
        job_context_put(p);
        uint8_t* next=(uint8_t*)job_context_take(0x50000u);
        check(next==p);
    }
    job_context_put(p);
    puts("PASS: 128 write-watch LS reuse cycles, page intersections and non-LS sentinels");
    return 0;
}
