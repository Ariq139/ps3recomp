#ifndef PS3RECOMP_SPU_NATIVE_XRD_LIVE_LAYOUT_H
#define PS3RECOMP_SPU_NATIVE_XRD_LIVE_LAYOUT_H
#include <stdint.h>

/* Captured three-slot LS ring geometry. The native arithmetic uses its own
 * two host buffers; this layout recovers the original transfer locations
 * and retained bytes that are later published as command padding. */
enum { XRD_LIVE_SLOT_BYTES=8192, XRD_LIVE_RING_BYTES=24576, XRD_LIVE_PACKET_BYTES=2048 };
typedef struct xrd_live_layout {
    uint32_t base,vsrc,vdst,isrc,indices;
    unsigned vget,vput,cull,index_slot;
    uint32_t index_dst;
} xrd_live_layout;
static inline int xrd_live_layout_init(xrd_live_layout *l,unsigned image,uint32_t base,
    uint32_t vsrc,uint32_t vdst,uint32_t isrc,unsigned indices,unsigned cull)
{
    if(!l||(base&15u)||base>262144u-XRD_LIVE_RING_BYTES||!indices||indices%3||indices>196608u||cull>1)return -1;
    unsigned input,output;
    switch(image){
    case 20482:case 20483:input=output=8160;break;
    case 20484:input=output=7840;break;
    case 20489:input=7840;output=5600;break;
    default:return -1;
    }
    *l=(xrd_live_layout){base,vsrc,vdst,isrc,indices,input,output,cull,0,0};return 0;
}
static inline int xrd_live_layout_span(unsigned slot,unsigned off,unsigned n,uint32_t *rel)
{
    if(!rel||slot>=3||off>=XRD_LIVE_SLOT_BYTES||!n||n>XRD_LIVE_SLOT_BYTES-off)return -1;
    *rel=slot*XRD_LIVE_SLOT_BYTES+off;return 0;
}
static inline int xrd_live_layout_vertex(const xrd_live_layout *l,int writing,uint32_t ea,unsigned n,uint32_t *rel)
{
    uint32_t start=writing?l->vdst:l->vsrc,chunk=writing?l->vput:l->vget;
    if(ea<start||!chunk)return -1;
    uint32_t d=ea-start;
    if(!writing&&d%chunk)return -1;
    return xrd_live_layout_span((d/chunk)%3,d%chunk,n,rel);
}
static inline int xrd_live_layout_index_get(const xrd_live_layout *l,uint32_t ea,unsigned n,uint32_t *rel)
{
    if(ea<l->isrc||(ea-l->isrc)%8160u)return -1;
    return xrd_live_layout_span(((ea-l->isrc)/8160u)%3,32,n,rel);
}
static inline int xrd_live_layout_index_chunk(xrd_live_layout *l,unsigned done,uint32_t dst)
{
    if(done%4080u||done>=l->indices||(dst&1u))return -1;
    l->index_slot=(done/4080u)%3;l->index_dst=dst;return 0;
}
static inline int xrd_live_layout_index_put(const xrd_live_layout *l,uint32_t ea,unsigned n,uint32_t *rel)
{
    if(ea<l->index_dst)return -1;
    unsigned start=l->cull?(l->index_dst&15u):32u;
    if(ea-l->index_dst>=XRD_LIVE_SLOT_BYTES-start)return -1;
    return xrd_live_layout_span(l->index_slot,start+ea-l->index_dst,n,rel);
}
static inline int xrd_live_layout_packet(const xrd_live_layout *l,unsigned pass,unsigned n,uint32_t *rel)
{
    if(pass>2||n>XRD_LIVE_PACKET_BYTES||(n&15u))return -1;
    unsigned next=l->indices/4080u+1;
    if(next<2)next=2;
    return xrd_live_layout_span(next%3,32+pass*XRD_LIVE_PACKET_BYTES,n,rel);
}
#endif
