#ifndef PS3RECOMP_SPU_NATIVE_XRD_LIVE_PACKETS_H
#define PS3RECOMP_SPU_NATIVE_XRD_LIVE_PACKETS_H
#include "spu_native_xrd_live_index.h"

/* Semantic RSX command words only. The observed DMA rounds the size to
 * 16 bytes and may expose previously written LS padding. Do not fabricate
 * those bytes, or use this builder as a live publication API. */
typedef struct xrd_packet { uint32_t *words; unsigned capacity,used; int failed; } xrd_packet;
static inline void xrd_packet_word(xrd_packet *b,uint32_t w)
{ if(b->used>=b->capacity)b->failed=1;else b->words[b->used++]=w; }
static inline void xrd_packet_pair(xrd_packet *b,uint32_t a,uint32_t v)
{ xrd_packet_word(b,a);xrd_packet_word(b,v); }
static inline void xrd_packet_vertex(xrd_packet *b,unsigned attr,uint32_t fmt,uint32_t offset)
{ xrd_packet_pair(b,0x41740+4*attr,fmt);xrd_packet_pair(b,0x41680+4*attr,offset); }
static inline int xrd_packet_build(xrd_packet *b,unsigned image,const uint8_t p[144],unsigned pass,unsigned count)
{
    if(!b||!b->words||!p||pass>2||count>196608u||count%3)return -1;
    const unsigned stride=xrd_index_be32(p+0x64)&65535u,attr=xrd_index_be32(p+0x70),ext=xrd_index_be32(p+0x78),extra=ext>>16;
    const uint32_t base=xrd_index_be32(p+0x48),other=xrd_index_be32(p+0x74),index=xrd_index_be32(p+(pass?0x50:0x58));
    if((image==20482||image==20489)?stride!=20:image==20483?stride!=24:image==20484?stride!=28:1)return -1;
    if((attr&~0x10000752u)||(attr&0x12u)!=0x12u||((attr&0x600u)&&extra!=4&&extra!=8)||
       (ext&0xffu)>2||base>UINT32_MAX-28u||other>UINT32_MAX-4u||(index&1u)||(!count&&pass))return -1;
    b->used=0;b->failed=0;
    if(!count){xrd_packet_word(b,0x20000);return b->failed?-1:0;}
    if(!pass)xrd_packet_pair(b,0x4183c,0);
    xrd_packet_pair(b,0x41710,0);for(unsigned i=0;i<3;++i)xrd_packet_pair(b,0x41714,0);
    xrd_packet_vertex(b,0,stride<<8|0x32,base);
    xrd_packet_vertex(b,2,pass!=1?(stride<<8|0x16):2,pass!=1?base+12:0);
    int tangent=!pass&&(image==20483||image==20484),color=!pass&&(attr&0x40),uv=(pass!=1||(ext&255u)==2)&&(attr&0x100);
    xrd_packet_vertex(b,15,tangent?(stride<<8|0x16):2,tangent?base+16:0);
    xrd_packet_vertex(b,3,color?(stride<<8|0x44):4,color?base+(image==20484?20:16):0);
    xrd_packet_vertex(b,8,uv?(stride<<8|0x23):2,uv?base+stride-4:0);
    if(!pass&&(attr&0x200))xrd_packet_vertex(b,9,extra<<8|0x23,other);
    if(!pass&&(attr&0x400))xrd_packet_vertex(b,10,extra<<8|0x23,other+((attr&0x200)?4:0));
    xrd_packet_pair(b,0x41714,0);xrd_packet_word(b,0x8181c);xrd_packet_word(b,index);xrd_packet_word(b,pass?0x11:0x10);
    xrd_packet_pair(b,0x41808,5);
    unsigned done=0,first=(128-(index&127u))/2;
    if((index&127u)&&count>first){xrd_packet_pair(b,0x41824,(first-1)<<24);done=first;}
    if(done<count){
        unsigned blocks=(count-done+255u)/256u;
        xrd_packet_word(b,0x40001824u|(blocks*4u)<<16);
        while(done<count){unsigned n=count-done<256?count-done:256;xrd_packet_word(b,((n-1)<<24)|done);done+=n;}
    }
    xrd_packet_pair(b,0x41808,0);
    if(!pass&&(attr&0x200))xrd_packet_vertex(b,9,2,0);
    if(!pass&&(attr&0x400))xrd_packet_vertex(b,10,2,0);
    xrd_packet_word(b,0x20000);return b->failed?-1:0;
}
#endif
