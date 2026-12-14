/* Native Windows regression: real GetWriteWatch/ResetWriteWatch and FLS
 * reuse, without depending on a title or a lifted job. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../spu_job_context_cache.h"

#define TEST_LS_OFFSET 2048u
#define TEST_LS_BYTES 262144u
#define TEST_CONTEXT_BYTES (TEST_LS_OFFSET+TEST_LS_BYTES+128u)
static uint8_t image[TEST_LS_BYTES], expected[TEST_LS_BYTES];
static uint32_t rng=0xa96f7bfcu;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}

int main(void)
{
    assert(_putenv("SPU_JOB_RESET_WRITE_WATCH=1")==0);
    uint8_t* ctx=job_context_take(TEST_CONTEXT_BYTES);
    assert(ctx);
    if(!job_context_header(ctx)->tracking){
        job_context_destroy(ctx);
        puts("SKIP: write-watch allocation unavailable");
        return 77;
    }
    for(unsigned i=0;i<TEST_LS_BYTES;i++)image[i]=(uint8_t)next();
    const unsigned prefixes[]={26592u,29408u,TEST_LS_BYTES,16u,4096u,32768u};
    for(unsigned t=0;t<256;t++){
        const unsigned prefix=prefixes[t%(sizeof(prefixes)/sizeof(prefixes[0]))];
        uint8_t* ls=ctx+TEST_LS_OFFSET;
        memcpy(expected,ls,TEST_LS_BYTES);
        memset(expected+prefix,0,TEST_LS_BYTES-prefix);
        assert(job_context_clear_watched_ls(ctx,ls+prefix,TEST_LS_BYTES-prefix));
        assert(!memcmp(expected,ls,TEST_LS_BYTES));
        /* The runtime clears non-LS fields before resetting the watch. */
        memset(ctx,0,TEST_LS_OFFSET);
        memset(ls+TEST_LS_BYTES,0,TEST_CONTEXT_BYTES-TEST_LS_OFFSET-TEST_LS_BYTES);
        job_context_reset_watch(ctx);
        assert(job_context_header(ctx)->tracking);
        memcpy(ls,image,prefix);
        memcpy(expected,image,prefix);
        assert(!memcmp(expected,ls,TEST_LS_BYTES));
        for(unsigned w=0;w<32;w++){
            unsigned at=next()%TEST_LS_BYTES,n=1+next()%8192;
            if(n>TEST_LS_BYTES-at)n=TEST_LS_BYTES-at;
            memset(ls+at,(uint8_t)next(),n);
        }
        memset(ctx,0x7b,TEST_LS_OFFSET);
        memset(ls+TEST_LS_BYTES,0x8d,TEST_CONTEXT_BYTES-TEST_LS_OFFSET-TEST_LS_BYTES);
        job_context_put(ctx);
        uint8_t* reused=job_context_take(TEST_CONTEXT_BYTES);
        assert(reused==ctx);ctx=reused;
    }
    job_context_destroy(ctx);
    puts("PASS: 256 native write-watch prefix reset and FLS reuse lifetimes");
    return 0;
}
