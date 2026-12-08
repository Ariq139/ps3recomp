/* Single-owner, byte-granular staging ring. Each allocation is pending
 * until the actual command-list submission fence is assigned. No guessed
 * fence values, no waits, no reuse of unsubmitted or in-flight bytes. */
#ifndef PS3_RSX_UPLOAD_RING_H
#define PS3_RSX_UPLOAD_RING_H
#include <stdint.h>
#define RSX_UPLOAD_RING_RECORDS 4096u
#define RSX_UPLOAD_RING_ALIGNMENT 512u
typedef struct { uint64_t end,fence; } rsx_upload_ring_record;
typedef struct {
    uint64_t head,tail,last_seal;
    unsigned first,count,pending;
    rsx_upload_ring_record records[RSX_UPLOAD_RING_RECORDS];
} rsx_upload_ring;
static inline void rsx_upload_ring_collect(rsx_upload_ring* r,uint64_t done)
{
    while(r->count){
        const rsx_upload_ring_record* q=&r->records[r->first];
        if(!q->fence||q->fence>done)break;
        r->head=q->end;
        r->first=(r->first+1u)%RSX_UPLOAD_RING_RECORDS;
        --r->count;
    }
    if(!r->count){r->head=r->tail=0;r->first=0;}
}
static inline int rsx_upload_ring_take(rsx_upload_ring* r,uint64_t capacity,
                                      uint64_t bytes,uint64_t* offset)
{
    if(!offset||!capacity||(capacity&(capacity-1u))||
       capacity<RSX_UPLOAD_RING_ALIGNMENT||!bytes||bytes>capacity||
       r->count>=RSX_UPLOAD_RING_RECORDS||r->tail<r->head||
       r->tail-r->head>capacity)return 0;
    const uint64_t mask=RSX_UPLOAD_RING_ALIGNMENT-1u;
    if(r->tail>UINT64_MAX-mask)return 0;
    uint64_t start=(r->tail+mask)&~mask;
    uint64_t off=start&(capacity-1u);
    if(bytes>capacity-off){
        uint64_t pad=capacity-off;
        if(start>UINT64_MAX-pad)return 0;
        start+=pad;off=0;
    }
    if(start>UINT64_MAX-bytes)return 0;
    const uint64_t end=start+bytes;
    if(end-r->head>capacity)return 0;
    const unsigned i=(r->first+r->count)%RSX_UPLOAD_RING_RECORDS;
    r->records[i].end=end;r->records[i].fence=0;
    ++r->count;++r->pending;r->tail=end;*offset=off;
    return 1;
}
static inline int rsx_upload_ring_seal(rsx_upload_ring* r,uint64_t fence)
{
    if(!r->pending)return 1;
    if(!fence||fence<=r->last_seal||r->pending>r->count)return 0;
    const unsigned start=r->count-r->pending;
    for(unsigned i=start;i<r->count;i++)
        if(r->records[(r->first+i)%RSX_UPLOAD_RING_RECORDS].fence)return 0;
    for(unsigned i=start;i<r->count;i++)
        r->records[(r->first+i)%RSX_UPLOAD_RING_RECORDS].fence=fence;
    r->last_seal=fence;r->pending=0;
    return 1;
}
#endif
