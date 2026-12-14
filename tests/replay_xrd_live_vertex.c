/* Offline only: feed captured ordinary DMA payloads to the vertex phase.
 * No original lift, guest binary file, VM or live memory access is needed. */
#include "../runtime/spu/spu_native_xrd_live_vertex.h"
#include <stdio.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif

typedef struct replay { uint32_t left, consumed; } replay;
static int word(uint32_t *v)
{
    uint8_t b[4];
    if(fread(b,1,4,stdin)!=4)return -1;
    *v=(uint32_t)b[0]|((uint32_t)b[1]<<8)|((uint32_t)b[2]<<16)|((uint32_t)b[3]<<24);
    return 0;
}
static int transfer(replay *r,uint32_t command,uint32_t ea,void *dst,const void *src,uint32_t n)
{
    uint32_t op,addr,size;
    if(!r->left||word(&op)||word(&addr)||word(&size))return -1;
    if(op!=command||addr!=ea||size!=n||n>8160u){
        fprintf(stderr,"DMA mismatch event %u: actual %X/%08X/%u expected %X/%08X/%u\n",
                r->consumed,command,ea,n,op,addr,size);
        return -1;
    }
    if(dst){if(fread(dst,1,n,stdin)!=n)return -1;}
    else {
        uint8_t expected[8160];
        if(fread(expected,1,n,stdin)!=n)return -1;
        const uint8_t *actual=src;
        for(unsigned i=0;i<n;++i)if(expected[i]!=actual[i]){
            fprintf(stderr,"PUT byte mismatch event %u EA %08X offset %u: %02X != %02X\n",
                    r->consumed,ea,i,actual[i],expected[i]);
            return -1;
        }
    }
    --r->left;++r->consumed;return 0;
}
static int get(void *u,uint32_t ea,void *dst,uint32_t n)
{ return transfer(u,0x40,ea,dst,NULL,n); }
static int put(void *u,uint32_t ea,const void *src,uint32_t n)
{ return transfer(u,0x20,ea,NULL,src,n); }

int main(void)
{
#ifdef _WIN32
    if(_setmode(_fileno(stdin),_O_BINARY)==-1)return 2;
#endif
    xrd_live_vertex_plan p;
    replay r={0,0};
    uint32_t matrix[256*16];
    if(word(&p.image)||word(&p.src)||word(&p.dst)||word(&p.count)||
       word(&p.matrices)||word(&r.left)||!p.matrices||p.matrices>256||
       !r.left||r.left>16384)return 2;
    for(unsigned i=0;i<p.matrices*16;++i)if(word(&matrix[i]))return 2;
    p.matrix_or_palette=matrix;
    if(xrd_live_vertex_phase(&p,get,put,&r)||r.left||fgetc(stdin)!=EOF){
        fprintf(stderr,"vertex phase failed: consumed %u events, %u remain\n",r.consumed,r.left);
        return 1;
    }
    printf("matched %u vertices, %u transfers (vertex phase only)\n",p.count,r.consumed);
    return 0;
}
