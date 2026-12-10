#ifndef XRD_NATIVE_6E7_JOB24_H
#define XRD_NATIVE_6E7_JOB24_H
#include "spu_native_xrd_6e7_vertex.h"

/* Replay-only model of the observed 24/24-byte and 28/28-byte rigid, no-secondary-output
 * path. Parameters have already been decoded and verified by the caller.
 * No claim is made about guest ownership, coherence, or other job modes. */
typedef int (*xrd6_read_fn)(void *user, uint32_t ea, void *dst, uint32_t bytes);
typedef int (*xrd6_write_fn)(void *user, uint32_t ea, const void *src, uint32_t bytes);
enum { XRD6_CHUNK_VERTICES = 340, XRD3459_CHUNK_VERTICES = 280, XRD6_MAX_REPLAY_VERTICES = 1024 };
static inline uint32_t xrd6_be_word(const uint8_t *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static inline void xrd6_store_be_word(uint8_t *p, uint32_t v)
{
    p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v;
}
/* Full aligned span, then descending naturally aligned 8/4-byte pieces.
 * This is the observed lifted tail publication, not a rounded-up write. */
static inline int xrd6_publish_tail(xrd6_write_fn write,void *user,
    uint32_t ea,const void *data,uint32_t bytes)
{
    const uint8_t *p=(const uint8_t*)data;
    const unsigned bulk=bytes&~15u;
    if (bulk && write(user,ea,p,bulk)) return -1;
    unsigned off=bulk;
    if (bytes&8u) { if (write(user,ea+off,p+off,8)) return -1; off+=8; }
    if (bytes&4u) { if (write(user,ea+off,p+off,4)) return -1; }
    return 0;
}
/* Return 0 after publication, -1 for invalid input or terminal callback error.
 * Never fall back after calling this function unless preflight was separate.
 * Two chunk buffers model the original lookahead GET before the current PUT.
 * They are not local store: no image, CRT, register file or descriptor staging. */
static inline int xrd6_job(uint32_t src, uint32_t dst, unsigned count, unsigned stride,
                           const uint32_t matrix[16], xrd6_read_fn read,
                             xrd6_write_fn write, void *user)
{
    if (!matrix || !read || !write || !count || (stride!=24 && stride!=28) ||
        count>XRD6_MAX_REPLAY_VERTICES ||
        (src&15) || (dst&15) || src<0x10000 || dst<0x10000) return -1;
    const unsigned words=stride/4u;
    const unsigned chunk=stride==24?XRD6_CHUNK_VERTICES:XRD3459_CHUNK_VERTICES;
    uint64_t bytes=(uint64_t)count*stride;
    /* Full-chunk path always prefetches one more 8160/7840-byte block,
     * even for a short or absent remainder. Include that read footprint. */
    uint64_t read_bytes=count<chunk?((bytes+15u)&~UINT64_C(15)):
        (uint64_t)(count/chunk+1)*chunk*stride;
    if ((uint64_t)src+read_bytes>UINT64_C(0x100000000) || (uint64_t)dst+bytes>UINT64_C(0x100000000) ||
        (src!=dst && (uint64_t)src+read_bytes>dst && (uint64_t)dst+bytes>src)) return -1;
    uint32_t buf[2][XRD6_CHUNK_VERTICES*6];
    unsigned done=0, slot=0;
    unsigned current=count<chunk?count:chunk;
    if (read(user,src,buf[slot],(current*stride+15u)&~15u)) return -1;
    while (done<count) {
        unsigned next=count-done-current;
        if (next>chunk) next=chunk;
        if (current==chunk &&
            read(user,src+(done+current)*stride,buf[slot^1],chunk*stride)) return -1;
        /* In-place endian conversion; unsigned char may alias the words. */
        for (unsigned i=0;i<current*words;++i) buf[slot][i]=xrd6_be_word((uint8_t*)&buf[slot][i]);
        const unsigned bulk=current&~3u;
        if (xrd6_vertex(buf[slot],buf[slot],matrix,bulk,words)) return -1;
        if (bulk!=current) {
            uint32_t tail[4*7]={0};
            memcpy(tail,buf[slot]+bulk*words,(current-bulk)*stride);
            if (xrd6_vertex(tail,tail,matrix,4,words)) return -1;
            memcpy(buf[slot]+bulk*words,tail,(current-bulk)*stride);
        }
        for (unsigned i=0;i<current*words;++i) xrd6_store_be_word((uint8_t*)&buf[slot][i],buf[slot][i]);
        if (xrd6_publish_tail(write,user,dst+done*stride,buf[slot],current*stride)) return -1;
        done+=current; current=next; slot^=1;
    }
    return 0;
}
static inline int xrd6_job24(uint32_t src, uint32_t dst, unsigned count,
                             const uint32_t matrix[16], xrd6_read_fn read,
                             xrd6_write_fn write, void *user)
{ return xrd6_job(src,dst,count,24,matrix,read,write,user); }
#endif
