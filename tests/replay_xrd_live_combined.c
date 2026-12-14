/* Exercise the shared staged-job core through a synchronous mock MFC.
 * Recorded GETs are inputs; all PUT bytes and transfer metadata are oracles. */
#include "../runtime/spu/spu_native_xrd_live_job.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
static int word(uint32_t *v)
{
    uint8_t b[4];if(fread(b,1,4,stdin)!=4)return -1;
    *v=(uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;return 0;
}
typedef struct replay { unsigned left,consumed; } replay;
static int range(void *u,uint32_t ea,uint32_t n,int wr)
{ (void)u;(void)wr;return ea>=0x10000u&&n&&(uint64_t)ea+n<=UINT64_C(0x100000000); }
static int dma(void *u,uint32_t op,uint32_t lsa,uint32_t ea,uint32_t n,uint32_t tag,uint8_t *data)
{
    replay *r=u;uint32_t cmd,addr,size,t,ls;
    if(!r->left||word(&cmd)||word(&addr)||word(&size)||word(&t)||word(&ls)||
       !n||n>8160||op!=cmd||ea!=addr||n!=size||tag!=t||lsa!=ls){
        fprintf(stderr,"DMA mismatch at event %u\n",r->consumed);return -1;
    }
    uint8_t b[8160];if(fread(op==0x40?data:b,1,n,stdin)!=n)return -1;
    if(op==0x20&&memcmp(b,data,n)){fprintf(stderr,"PUT mismatch at event %u\n",r->consumed);return -1;}
    --r->left;++r->consumed;return 0;
}
int main(void)
{
#ifdef _WIN32
    if(_setmode(_fileno(stdin),_O_BINARY)==-1)return 2;
#endif
    uint32_t image,matrices,events,base,weights[256*16];uint8_t p[144],projection[64],ring[XRD_LIVE_RING_BYTES];
    if(word(&image)||word(&matrices)||word(&events)||word(&base)||!matrices||matrices>256||!events||events>16384||
       fread(p,1,144,stdin)!=144||fread(projection,1,64,stdin)!=64)return 2;
    for(unsigned i=0;i<matrices*16;++i)if(word(&weights[i]))return 2;
    if(fread(ring,1,sizeof ring,stdin)!=sizeof ring)return 2;
    xrd_live_job j;
    if(!xrd_live_prepare(&j,image,base,p,projection,weights,matrices,range,NULL)){fprintf(stderr,"preflight declined\n");return 2;}
    uint8_t *vertex=malloc(j.vertices*j.stride);xrd_clip_point *points=malloc(j.vertices*sizeof(*points));
    if(!vertex||!points){free(vertex);free(points);return 2;}
    replay oracle={events,0};xrd_live_run r;
    int rc=xrd_live_execute(&r,&j,ring,vertex,points,dma,&oracle)||oracle.left||fgetc(stdin)!=EOF;
    if(!rc)printf("matched %u vertices %u input_indices %u kept_indices %u transfers %u packets %u semantic %u padding\n",
                  j.vertices,j.indices,r.kept,r.transfers,r.packets,r.semantic,r.padding);
    else fprintf(stderr,"phase %u failed after %u transfers\n",r.phase,oracle.consumed);
    free(points);free(vertex);return rc;
}
