/* Offline composition of the three XRD workload phases. Recorded GETs are
 * inputs; recorded PUTs are comparison oracles, never model inputs.
 * Command padding and channel/LS lifecycle are deliberately not modeled. */
#include "../runtime/spu/spu_native_xrd_live_vertex.h"
#include "../runtime/spu/spu_native_xrd_live_packets.h"
#include "../runtime/spu/spu_native_xrd_live_clip.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif

typedef struct replay {
    unsigned left, consumed, phase, vertex_bytes, vertex_used;
    uint32_t vertex_ea;
    uint8_t *vertex;
    unsigned semantic, padding, packets;
} replay;
static int word(uint32_t *v)
{
    uint8_t b[4];if(fread(b,1,4,stdin)!=4)return -1;
    *v=(uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;return 0;
}
static int transfer(replay *r,uint32_t op,uint32_t ea,uint32_t n,void *dst,const void *src,unsigned compare)
{
    uint32_t cmd,addr,size,tag;
    if(!r->left||word(&cmd)||word(&addr)||word(&size)||word(&tag)||
       !n||n>8160u||op!=cmd||ea!=addr||n!=size||tag!=(op==0x40?3u:0u)||compare>n){
        fprintf(stderr,"phase %u DMA mismatch at event %u\n",r->phase,r->consumed);return -1;
    }
    uint8_t b[8160];if(fread(dst?dst:b,1,n,stdin)!=n)return -1;
    if(!dst&&memcmp(b,src,compare)){
        unsigned i=0;while(i<compare&&b[i]==((const uint8_t*)src)[i])++i;
        fprintf(stderr,"phase %u PUT mismatch at event %u byte %u\n",r->phase,r->consumed,i);return -1;
    }
    --r->left;++r->consumed;return 0;
}
static int get(void *u,uint32_t ea,void *dst,uint32_t n)
{ return transfer(u,0x40,ea,n,dst,NULL,0); }
static int put(void *u,uint32_t ea,const void *src,uint32_t n)
{
    replay *r=u;
    if(r->phase==1&&((uint64_t)r->vertex_ea+r->vertex_used!=ea||n>r->vertex_bytes-r->vertex_used))return -1;
    if(transfer(r,0x20,ea,n,NULL,src,n))return -1;
    if(r->phase==1){memcpy(r->vertex+r->vertex_used,src,n);r->vertex_used+=n;}
    return 0;
}
static int packet(replay *r,unsigned image,const uint8_t p[144],unsigned pass,unsigned count)
{
    uint32_t words[1024];uint8_t b[4096];xrd_packet out={words,1024,0,0};
    if(xrd_packet_build(&out,image,p,pass,count))return -1;
    unsigned semantic=4*out.used,n=(semantic+15u)&~15u;
    for(unsigned i=0;i<out.used;++i)xrd6_store_be_word(b+4*i,words[i]);
    /* Only the semantic bytes have been generated. Padding is counted,
     * not copied from the oracle, not fabricated, and not compared. */
    if(transfer(r,0x20,xrd_index_be32(p+(pass==0?0x6c:pass==1?0x7c:0x84)),n,NULL,b,semantic))return -1;
    r->semantic+=semantic;r->padding+=n-semantic;++r->packets;return 0;
}
int main(void)
{
#ifdef _WIN32
    if(_setmode(_fileno(stdin),_O_BINARY)==-1)return 2;
#endif
    uint32_t image,matrices,events,weights[256*16];uint8_t p[144],matrix[64];
    if(word(&image)||word(&matrices)||word(&events)||!matrices||matrices>256||!events||events>16384||
       fread(p,1,sizeof p,stdin)!=sizeof p||fread(matrix,1,64,stdin)!=64)return 2;
    for(unsigned i=0;i<matrices*16;++i)if(word(&weights[i]))return 2;
    unsigned stride=xrd_index_be32(p+0x64)&65535u;
    unsigned vertices=xrd_index_be32(p+0x5c),indices=xrd_index_be32(p+0x60),kept=0;
    if(!vertices||vertices>65536||!indices||indices%3||indices>196608||
       ((image==20482||image==20489)?stride!=20:image==20483?stride!=24:image==20484?stride!=28:1))return 2;
    if(!xrd_clip_affine(weights,matrices)){fprintf(stderr,"non-affine vertex matrix\n");return 2;}
    xrd_live_vertex_plan plan={image,xrd_index_be32(p+0x40),xrd_index_be32(p+0x44),vertices,matrices,weights};
    replay r={0};r.left=events;r.phase=1;r.vertex_ea=plan.dst;r.vertex_bytes=vertices*stride;
    r.vertex=malloc(r.vertex_bytes);
    xrd_clip_point *points=malloc(sizeof(*points)*vertices);int rc=2;
    if(!r.vertex||!points)goto cleanup;
    if(xrd_live_vertex_phase(&plan,get,put,&r)||r.vertex_used!=r.vertex_bytes)goto mismatch;
    r.phase=2;
    if(xrd_clip_project(points,r.vertex,vertices,stride,matrix)||
       xrd_index_phase_impl(points,vertices,xrd_index_be32(p+0x4c),xrd_index_be32(p+0x54),indices,
                       !!(xrd_index_be32(p+0x68)&0x10000),get,put,&r,&kept,xrd_clip_keep))goto mismatch;
    r.phase=3;
    if(packet(&r,image,p,0,kept)||((xrd_index_be32(p+0x78)&255u)&&packet(&r,image,p,1,indices))||
       (xrd_index_be32(p+0x80)&&packet(&r,image,p,2,indices))||r.left||fgetc(stdin)!=EOF)goto mismatch;
    printf("matched %u vertices %u input_indices %u kept_indices %u transfers %u packets %u semantic %u padding\n",
           vertices,indices,kept,r.consumed,r.packets,r.semantic,r.padding);
    rc=0;goto cleanup;
mismatch:
    fprintf(stderr,"phase %u failed after %u transfers, %u remain\n",r.phase,r.consumed,r.left);rc=1;
cleanup:
    free(points);free(r.vertex);return rc;
}
