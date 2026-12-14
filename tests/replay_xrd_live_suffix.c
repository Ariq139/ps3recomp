/* Isolated index candidate and independent RSX packet semantic replay. */
#include "../runtime/spu/spu_native_xrd_live_packets.h"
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
typedef struct replay {unsigned left,consumed;} replay;
static int transfer(replay *r,uint32_t op,uint32_t ea,uint32_t n,void *dst,const void *src)
{
    uint32_t cmd,addr,size;
    if(!r->left||word(&cmd)||word(&addr)||word(&size)||size>8160||op!=cmd||ea!=addr||n!=size){
        fprintf(stderr,"index DMA mismatch at event %u\n",r->consumed);return -1;
    }
    uint8_t b[8160];if(fread(dst?dst:b,1,n,stdin)!=n)return -1;
    if(!dst&&memcmp(b,src,n)){fprintf(stderr,"index PUT mismatch at event %u\n",r->consumed);return -1;}
    --r->left;++r->consumed;return 0;
}
static int get(void *u,uint32_t ea,void *dst,uint32_t n){return transfer(u,0x40,ea,n,dst,NULL);}
static int put(void *u,uint32_t ea,const void *src,uint32_t n){return transfer(u,0x20,ea,n,NULL,src);}
static int index_test(void)
{
    uint32_t vertices,count,src,dst,cull,events;unsigned kept=0;uint8_t matrix[64];
    if(word(&vertices)||word(&count)||word(&src)||word(&dst)||word(&cull)||word(&events)||
       !vertices||vertices>65536u||!events||events>16384u||cull>1||fread(matrix,1,64,stdin)!=64)return 2;
    uint8_t *xyz=malloc(12u*vertices);xrd_index_point *points=malloc(sizeof(*points)*vertices);
    if(!xyz||!points){free(xyz);free(points);return 2;}
    replay r={events,0};int rc=2;
    if(fread(xyz,1,12u*vertices,stdin)==12u*vertices&&!xrd_index_project(points,xyz,vertices,matrix)){
        rc=xrd_index_phase(points,vertices,src,dst,count,cull,get,put,&r,&kept)||r.left||fgetc(stdin)!=EOF;
        if(!rc)printf("matched %u indices, %u transfers\n",kept,r.consumed);
    }
    free(xyz);free(points);return rc;
}
static int packet_test(void)
{
    uint32_t image,pass,count,n;uint8_t p[144],expected[4096];uint32_t words[1024];
    if(word(&image)||word(&pass)||word(&count)||word(&n)||!n||n>sizeof(expected)||
       fread(p,1,sizeof p,stdin)!=sizeof p||fread(expected,1,n,stdin)!=n||fgetc(stdin)!=EOF)return 2;
    xrd_packet b={words,1024,0,0};
    if(xrd_packet_build(&b,image,p,pass,count)||((b.used*4u+15u)&~15u)!=n)return 1;
    for(unsigned i=0;i<b.used;++i)if(words[i]!=xrd_index_be32(expected+4*i)){
        fprintf(stderr,"packet word %u: %08X != %08X\n",i,words[i],xrd_index_be32(expected+4*i));return 1;}
    printf("matched %u semantic bytes, %u unmodeled padding bytes\n",b.used*4u,n-b.used*4u);return 0;
}
int main(int argc,char **argv)
{
#ifdef _WIN32
    if(_setmode(_fileno(stdin),_O_BINARY)==-1)return 2;
#endif
    if(argc!=2)return 2;
    if(!strcmp(argv[1],"index"))return index_test();
    if(!strcmp(argv[1],"packet"))return packet_test();
    return 2;
}
