#ifndef XRD_NATIVE_A96_JOB28_H
#define XRD_NATIVE_A96_JOB28_H
#include "spu_native_xrd_a96_vertex.h"
#include "spu_native_xrd_6e7_job24.h"

/* Replay-only same-stride 28/28 path, no secondary output. The
 * caller supplies the immutable decoded palette from cacheBuffer[1].
 * The input's full lookahead footprint must be readable, including padding.
 * A rejected index after callbacks start is terminal: never replay a job
 * whose writes may already have been published. */
enum { XRDA_CHUNK_VERTICES = 280, XRDA_MAX_REPLAY_VERTICES = 1024 };
static inline int xrdA_job28(uint32_t src,uint32_t dst,unsigned count,
    const uint32_t *palette,unsigned matrices,xrd6_read_fn read,
    xrd6_write_fn write,void *user)
{
    if(!palette||!matrices||matrices>256||!read||!write||!count||
        count>XRDA_MAX_REPLAY_VERTICES||(src&15)||(dst&15)||src<0x10000||dst<0x10000)return -1;
    const uint64_t bytes=(uint64_t)count*28;
    const uint64_t read_bytes=count<XRDA_CHUNK_VERTICES?((bytes+15u)&~UINT64_C(15)):
        (uint64_t)(count/XRDA_CHUNK_VERTICES+1)*XRDA_CHUNK_VERTICES*28;
    if((uint64_t)src+read_bytes>UINT64_C(0x100000000)||
        (uint64_t)dst+bytes>UINT64_C(0x100000000)||
        (src!=dst&&(uint64_t)src+read_bytes>dst&&(uint64_t)dst+bytes>src))return -1;
    uint32_t buf[2][XRDA_CHUNK_VERTICES*7];
    unsigned done=0,slot=0;
    unsigned current=count<XRDA_CHUNK_VERTICES?count:XRDA_CHUNK_VERTICES;
    if(read(user,src,buf[slot],(current*28+15u)&~15u))return -1;
    while(done<count){
        unsigned next=count-done-current;
        if(next>XRDA_CHUNK_VERTICES)next=XRDA_CHUNK_VERTICES;
        if(current==XRDA_CHUNK_VERTICES&&
            read(user,src+(done+current)*28,buf[slot^1],XRDA_CHUNK_VERTICES*28))return -1;
        for(unsigned i=0;i<current*7;++i)buf[slot][i]=xrd6_be_word((uint8_t*)&buf[slot][i]);
        const unsigned bulk=current&~3u;
        if (xrdA_vertex28(buf[slot],buf[slot],palette,matrices,bulk)) return -1;
        if (bulk!=current) {
            uint32_t tail[4*7]={0};
            memcpy(tail,buf[slot]+bulk*7,(current-bulk)*28);
            if (xrdA_vertex28(tail,tail,palette,matrices,4)) return -1;
            memcpy(buf[slot]+bulk*7,tail,(current-bulk)*28);
        }
        for(unsigned i=0;i<current*7;++i)xrd6_store_be_word((uint8_t*)&buf[slot][i],buf[slot][i]);
        if(xrd6_publish_tail(write,user,dst+done*28,buf[slot],current*28))return -1;
        done+=current;current=next;slot^=1;
    }
    return 0;
}
#endif
