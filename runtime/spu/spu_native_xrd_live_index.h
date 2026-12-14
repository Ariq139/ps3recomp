#ifndef PS3RECOMP_SPU_NATIVE_XRD_LIVE_INDEX_H
#define PS3RECOMP_SPU_NATIVE_XRD_LIVE_INDEX_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

/* OFFLINE candidate. Triangle classification uses host double precision as
 * a hypothesis, NOT recovered bit-exact SPU arithmetic. Never register it
 * for live execution. The input positions are the completed vertex phase. */
typedef struct xrd_index_point { double x,y,z,w; } xrd_index_point;
typedef int (*xrd_index_read)(void*,uint32_t,void*,uint32_t);
typedef int (*xrd_index_write)(void*,uint32_t,const void*,uint32_t);
static inline uint32_t xrd_index_be32(const uint8_t *p)
{ return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static inline uint32_t xrd_index_be16(const uint8_t *p)
{ return (uint32_t)p[0]<<8|p[1]; }
static inline double xrd_index_float(const uint8_t *p)
{ uint32_t w=xrd_index_be32(p);float f;memcpy(&f,&w,4);return f; }
static inline int xrd_index_project(xrd_index_point *out,const uint8_t *xyz,
    unsigned vertices,const uint8_t matrix[64])
{
    if(!out||!xyz||!matrix||!vertices||vertices>65536u)return -1;
    double m[16];for(unsigned i=0;i<16;++i){m[i]=xrd_index_float(matrix+4*i);if(!isfinite(m[i]))return -1;}
    for(unsigned i=0;i<vertices;++i){
        double x=xrd_index_float(xyz+12*i),y=xrd_index_float(xyz+12*i+4),z=xrd_index_float(xyz+12*i+8),r[4];
        if(!isfinite(x)||!isfinite(y)||!isfinite(z))return -1;
        for(unsigned j=0;j<4;++j)r[j]=x*m[j]+y*m[4+j]+z*m[8+j]+m[12+j];
        out[i]=(xrd_index_point){r[0],r[1],r[2],r[3]};
    }
    return 0;
}
static inline unsigned xrd_index_outcode(xrd_index_point p)
{
    /* Captures crossing W=0 distinguish signed W from abs(W), but do not
     * distinguish abs(W) from max(W,0). This is a tested hypothesis. */
    double w=fabs(p.w);
    return (unsigned)(p.x < -w)|((unsigned)(p.x > w)<<1)|((unsigned)(p.y < -w)<<2)|
           ((unsigned)(p.y > w)<<3)|((unsigned)(p.z < -w)<<4)|((unsigned)(p.z > w)<<5);
}
static inline int xrd_index_keep(xrd_index_point a,xrd_index_point b,xrd_index_point c)
{
    if(xrd_index_outcode(a)&xrd_index_outcode(b)&xrd_index_outcode(c))return 0;
    b.x-=a.x;b.y-=a.y;b.w-=a.w;c.x-=a.x;c.y-=a.y;c.w-=a.w;
    double det=a.x*(b.y*c.w-b.w*c.y)-a.y*(b.x*c.w-b.w*c.x)+a.w*(b.x*c.y-b.y*c.x);
    return det>0;
}
/* 2/4/8-byte head alignment, aligned bulk, 8/4/2 tail; no rounded writes. */
static inline int xrd_index_publish(xrd_index_write put,void *u,uint32_t ea,const uint8_t *p,unsigned n)
{
    for(unsigned k=2;k<=8;k*=2)if((ea&k)&&n>=k){if(put(u,ea,p,k))return -1;ea+=k;p+=k;n-=k;}
    unsigned bulk=n&~15u;if(bulk){if(put(u,ea,p,bulk))return -1;ea+=bulk;p+=bulk;n-=bulk;}
    for(unsigned k=8;k>=2;k/=2)if(n&k){if(put(u,ea,p,k))return -1;ea+=k;p+=k;}
    return 0;
}
/* 1360 triangles / 8160 bytes per chunk. Exact recorded transfer geometry,
 * including lookahead. count is the number of 16-bit indices, not triangles. */
typedef int (*xrd_index_keep_fn)(const void *,unsigned,unsigned,unsigned);
typedef int (*xrd_index_chunk_fn)(void *,unsigned,uint32_t);
static inline int xrd_index_phase_layout(const void *points,unsigned vertices,
    uint32_t src,uint32_t dst,unsigned count,int cull,xrd_index_read get,xrd_index_write put,
    void *u,unsigned *kept,xrd_index_keep_fn keep,xrd_index_chunk_fn begin_chunk)
{
    if(!keep||!points||!vertices||vertices>65536u||!count||count%3||count>196608u||
       !get||!put||!kept||src<0x10000u||dst<0x10000u||((src|dst)&15u))return -1;
    const unsigned chunk=4080;uint64_t read_bytes=count<chunk?((count*2u+15u)&~15u):(uint64_t)(count/chunk+1)*8160u;
    if((uint64_t)src+read_bytes>UINT64_C(0x100000000)||(uint64_t)dst+2ull*count>UINT64_C(0x100000000)||
       ((uint64_t)src+read_bytes>dst&&(uint64_t)dst+2ull*count>src))return -1;
    uint8_t buf[2][8160];unsigned done=0,current=count<chunk?count:chunk,slot=0,total=0;
    if(get(u,src,buf[0],(current*2u+15u)&~15u))return -1;
    while(done<count){
        unsigned next=count-done-current;if(next>chunk)next=chunk;
        if(current==chunk&&get(u,src+2u*(done+current),buf[slot^1],8160))return -1;
        uint8_t *b=buf[slot];unsigned n=0;
        for(unsigned i=0;i<current;i+=3){
            unsigned a=xrd_index_be16(b+2*i),q=xrd_index_be16(b+2*i+2),c=xrd_index_be16(b+2*i+4);
            if(a>=vertices||q>=vertices||c>=vertices)return -1;
            if(!cull||keep(points,a,q,c)){memmove(b+2*n,b+2*i,6);n+=3;}
        }
        if(begin_chunk&&begin_chunk(u,done,dst+2*total))return -1;
        if(xrd_index_publish(put,u,dst+2*total,b,2*n))return -1;
        total+=n;done+=current;current=next;slot^=1;
    }
    *kept=total;return 0;
}
static inline int xrd_index_phase_impl(const void *points,unsigned vertices,
    uint32_t src,uint32_t dst,unsigned count,int cull,xrd_index_read get,xrd_index_write put,
    void *u,unsigned *kept,xrd_index_keep_fn keep)
{ return xrd_index_phase_layout(points,vertices,src,dst,count,cull,get,put,u,kept,keep,NULL); }
static inline int xrd_index_keep_double(const void *points,unsigned a,unsigned b,unsigned c)
{ const xrd_index_point *p=points;return xrd_index_keep(p[a],p[b],p[c]); }
static inline int xrd_index_phase(const xrd_index_point *points,unsigned vertices,
    uint32_t src,uint32_t dst,unsigned count,int cull,xrd_index_read get,xrd_index_write put,
    void *u,unsigned *kept)
{ return xrd_index_phase_impl(points,vertices,src,dst,count,cull,get,put,u,kept,xrd_index_keep_double); }
#endif
