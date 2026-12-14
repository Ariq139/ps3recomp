#include "spu_helpers.h"
#include "spu_job_capture.h"
#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
/* Falsified hypothesis, test-only: the two-matrix position computation
 * is not a complete C281 workload. Keep this as a negative control, not
 * as a production replacement or a proof of the title format. */
typedef int (*xrd_c281_read)(void*,uint32_t,void*,uint32_t);
typedef int (*xrd_c281_write)(void*,uint32_t,const void*,uint32_t);
static inline uint32_t xrd_c281_be32(const uint8_t*p)
{ return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static inline void xrd_c281_store32(uint8_t*p,uint32_t v)
{ p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v; }
static inline u128 xrd_c281_splat(uint32_t v)
{ u128 x;for(unsigned i=0;i<4;++i)x._u32[i]=v;return x; }
static inline void xrd_c281_positions(uint8_t*buf,unsigned n,const uint32_t m[16],const uint32_t c[16])
{
    for(unsigned i=0;i<n;i+=4){
        u128 v[3]={{0}},p[4],o[4];unsigned k=n-i<4?n-i:4;
        for(unsigned j=0;j<k;++j)for(unsigned a=0;a<3;++a)v[a]._u32[j]=xrd_c281_be32(buf+16*(i+j)+4*a);
        for(unsigned a=0;a<4;++a){
            u128 t=spu_fm(xrd_c281_splat(m[4+a]),v[1]);
            t=spu_fma(xrd_c281_splat(m[a]),v[0],t);
            t=spu_fma(xrd_c281_splat(m[8+a]),v[2],t);
            p[a]=spu_fa(t,xrd_c281_splat(m[12+a]));
        }
        for(unsigned a=0;a<4;++a){
            u128 t=spu_fm(xrd_c281_splat(c[4+a]),p[1]);
            t=spu_fma(xrd_c281_splat(c[a]),p[0],t);
            t=spu_fma(xrd_c281_splat(c[8+a]),p[2],t);
            o[a]=spu_fma(xrd_c281_splat(c[12+a]),p[3],t);
        }
        for(unsigned j=0;j<k;++j)for(unsigned a=0;a<4;++a)xrd_c281_store32(buf+16*(i+j)+4*a,o[a]._u32[j]);
    }
}
typedef struct xrd_c281_plan { uint32_t src,dst,count,m[16],c[16]; } xrd_c281_plan;
static inline int xrd_c281_span(uint32_t ea,uint64_t bytes)
{ return ea>=0x10000u&&!(ea&15u)&&bytes&&(uint64_t)ea+bytes<=UINT64_C(0x100000000); }
static inline int xrd_c281_prepare(xrd_c281_plan*out,const uint8_t*p,const uint8_t*cache,unsigned selector)
{
    if(!out||!p||!cache||selector!=0||xrd_c281_be32(p+0x60)!=0x00100010||xrd_c281_be32(p+0x64)!=0x00100010)return 0;
    for(unsigned i=0x48;i<256;++i)if(p[i]&&!(i>=0x5c&&i<0x68))return 0;
    uint32_t src=xrd_c281_be32(p+0x40),dst=xrd_c281_be32(p+0x44),n=xrd_c281_be32(p+0x5c);
    if(!n||n>1024)return 0;
    uint64_t bytes=(uint64_t)n*16,reads=n<512?bytes:(uint64_t)(n/512+1)*8192;
    if(!xrd_c281_span(src,reads)||!xrd_c281_span(dst,bytes)||(src!=dst&&(uint64_t)src+reads>dst&&(uint64_t)dst+bytes>src))return 0;
    out->src=src;out->dst=dst;out->count=n;
    for(unsigned i=0;i<16;++i){out->m[i]=xrd_c281_be32(p+4*i);out->c[i]=xrd_c281_be32(cache+4*i);}
    return 1;
}
static inline int xrd_c281_execute(const xrd_c281_plan*p,xrd_c281_read read,xrd_c281_write write,void*u)
{
    if(!p||!read||!write)return -1;
    uint8_t buf[2][8192];unsigned slot=0,done=0,n=p->count<512?p->count:512;
    if(read(u,p->src,buf[slot],n*16))return -1;
    while(n){
        if(n==512&&read(u,p->src+(done+n)*16,buf[slot^1],8192))return -1;
        xrd_c281_positions(buf[slot],n,p->m,p->c);
        if(write(u,p->dst+done*16,buf[slot],n*16))return -1;
        done+=n;slot^=1;n=p->count-done;if(n>512)n=512;
    }
    return 0;
}

static spu_context ctx;
static void (*map[SPU_LS_SIZE/4])(spu_context*);
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
static jmp_buf jb;
#if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
uint64_t spu_workload_fingerprint(const void*data,size_t n)
{ const uint8_t*p=data;uint64_t h=1469598103934665603ULL;while(n--)h=(h^*p++)*1099511628211ULL;return h; }
#endif
static unsigned steps,ok,n,event;
static struct {uint32_t cmd,ea,size,tag;} dma[64];
static uint8_t guest[1<<20],expected[sizeof guest],image[SPU_LS_SIZE];
void spu_ls_watch_slow(uint32_t a,int b,const uint8_t*c,uint32_t d,uint32_t e){abort();}
void spu_register_function(uint32_t a,void(*f)(spu_context*)){map[a/4]=f;}
void spu_img_restore(spu_context*c,int32_t i){c->image_id=i;}
void spu_halt(spu_context*c){fprintf(stderr,"halt pc=%05x status=%x stop=%x\n",c->pc,c->status,c->stop_code);longjmp(jb,1);}
void spu_stop(spu_context*c){spu_halt(c);}
void spu_indirect_branch(spu_context*c){uint32_t pc=c->pc&SPU_LS_MASK;if(pc==0x3ff00){ok=1;longjmp(jb,1);}if(pc%4||!map[pc/4])spu_halt(c);map[pc/4](c);}
static void step(spu_context*c){if(++steps>100000)spu_halt(c);void(*f)(spu_context*)=g_spu_trampoline_fn;g_spu_trampoline_fn=0;if(f)f(c);else spu_indirect_branch(c);}
void spu_drain_call(spu_context*c,uint32_t ret){while((c->pc&SPU_LS_MASK)!=ret)step(c);g_spu_trampoline_fn=0;}
void spu_wrch(spu_context*c,uint32_t ch,u128 v){uint32_t x=v._u32[0];SPU_CAP_CHANNEL(c,1,ch,x);switch(ch){case MFC_LSA:c->mfc_lsa=x;break;case MFC_EAH:c->mfc_eah=x;break;case MFC_EAL:c->mfc_eal=x;break;case MFC_Size:c->mfc_size=x;break;case MFC_TagID:c->mfc_tag=x;break;case MFC_WrTagMask:c->mfc_tag_mask=x;break;case MFC_WrTagUpdate:break;case MFC_Cmd:{unsigned l=c->mfc_lsa,a=c->mfc_eal,z=c->mfc_size;if(n>=64)spu_halt(c);dma[n].cmd=x;dma[n].ea=a;dma[n].size=z;dma[n++].tag=c->mfc_tag;if(a<0x10000||a>=sizeof guest||z>sizeof guest-a||l>=SPU_LS_SIZE||z>SPU_LS_SIZE-l||!z||z>16384||c->mfc_eah||c->mfc_tag>=32||((l^a)&15)||(z>=16&&(z&15)))spu_halt(c);if(x==0x40)memcpy(c->ls+l,guest+a,z);else if(x==0x20)memcpy(guest+a,c->ls+l,z);else spu_halt(c);SPU_CAP_TRANSFER(c,x,l,a,z,c->ls+l);SPU_CAP_CMD_DONE(c);break;}default:fprintf(stderr,"unknown write %u\n",ch);spu_halt(c);}}
u128 spu_rdch(spu_context*c,uint32_t ch){if(ch==MFC_RdTagStat){SPU_CAP_CHANNEL(c,2,ch,c->mfc_tag_mask);return spu_make_preferred_u32(c->mfc_tag_mask);}if(ch==SPU_RdDec){SPU_CAP_CHANNEL(c,2,ch,0);return spu_make_preferred_u32(0);}spu_halt(c);return spu_make_preferred_u32(0);}
uint32_t spu_rchcnt(spu_context*c,uint32_t ch){spu_halt(c);return 0;}
void p5_job_C2810FE1_spu_recomp_register(void);void p5_job_C2810FE1_spu_func_00000000(spu_context*);
static void w32(uint8_t*p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static void w16(uint8_t*p,uint32_t v){p[0]=v>>8;p[1]=v;}
static uint32_t r32(const uint8_t*p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static uint32_t bits(float f){uint32_t v;memcpy(&v,&f,4);return v;}
static uint32_t rng=0x53ba3049u;
static uint32_t randword(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static uint32_t finite_word(void){return bits(((int)(randword()%8193)-4096)/2048.0f);}
static int check(uint32_t cmd,uint32_t ea,uint32_t size,unsigned tag){if(event>=n||dma[event].cmd!=cmd||dma[event].ea!=ea||dma[event].size!=size||dma[event].tag!=tag)return -1;++event;return 0;}
static int nr(void*u,uint32_t ea,void*d,uint32_t size){(void)u;if(check(0x40,ea,size,3))return -1;memcpy(d,expected+ea,size);return 0;}
static int nw(void*u,uint32_t ea,const void*d,uint32_t size){(void)u;if(check(0x20,ea,size,0))return -1;memcpy(expected+ea,d,size);return 0;}
static int run(void){ok=steps=n=0;if(!setjmp(jb)){g_spu_trampoline_fn=p5_job_C2810FE1_spu_func_00000000;while(1)step(&ctx);}return ok;}
int main(int argc,char**argv){
    if(argc!=2)return 2;
    FILE*f=fopen(argv[1],"rb");if(!f)return 2;size_t bytes=fread(image,1,sizeof image,f);fclose(f);
    uint64_t hash=1469598103934665603ULL;for(unsigned i=0;i<bytes;++i)hash=(hash^image[i])*1099511628211ULL;
    if(bytes!=25696||hash!=UINT64_C(0xC2810FE1F32B0D47))return 2;
    unsigned cp=0x3fbc0,dp=0x3fc00,io=(bytes+1023)&~1023u,st=io+1024,scratch=32768,stack=8192,cache=st+scratch+stack;
    p5_job_C2810FE1_spu_recomp_register();g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    const unsigned edges[]={1,2,3,4,5,7,8,9,507,508,509,510,511,512,513,514,515,516,1020,1021,1022,1023,1024};
    unsigned long total=0,matched=0,mismatched=0,transfers=0;
    for(unsigned test=0;test<2048;++test){
        unsigned count=test<sizeof edges/sizeof*edges?edges[test]:1+randword()%1024;
        unsigned src=0x10000,dst=test&1?src:0x20000;total+=count;
        memset(guest,0xcd,sizeof guest);for(unsigned i=0;i<count;++i)for(unsigned j=0;j<4;++j)w32(guest+src+i*16+4*j,j==3||test>=1536?randword():finite_word());
        memcpy(expected,guest,sizeof guest);spu_context_init(&ctx,0);ctx.image_id=20482;ctx.spurs_job_services=1;
        memcpy(ctx.ls,image,bytes);uint8_t*ls=ctx.ls;
        w32(ls+cp,io);w32(ls+cp+4,cache);w32(ls+cp+0x14,0x2003fbf0);w16(ls+cp+0x18,1);w16(ls+cp+0x1a,1);w32(ls+cp+0x1c,st);w32(ls+cp+0x20,st);w32(ls+cp+0x2c,0x50000);w32(ls+cp+0x34,0x3ff10);
        w32(ls+dp+4,0x40000);w16(ls+dp+8,bytes/16);w16(ls+dp+10,8);w32(ls+dp+0x14,256);w16(ls+dp+0x1c,512);w16(ls+dp+0x1e,scratch/16);w32(ls+dp+0x24,8);w32(ls+dp+0x30,256);w32(ls+dp+0x34,0x60000);w32(ls+dp+0x38,64);w32(ls+dp+0x3c,0x61000);
        for(unsigned j=0;j<16;++j){w32(ls+io+4*j,test>=1536?randword():finite_word());w32(ls+cache+4*j,test>=1536?randword():finite_word());}
        w32(ls+io+0x40,src);w32(ls+io+0x44,dst);w32(ls+io+0x5c,count);w32(ls+io+0x60,0x00100010);w32(ls+io+0x64,0x00100010);
        memset(ls+0x170,0,16);memset(ls+0x1c0,0,16);memset(ls+0x210,0,16);ctx.gpr[0]._u32[0]=0x3ff00;ctx.gpr[1]._u32[0]=st+scratch+stack-32;ctx.gpr[1]._u32[1]=stack-32;ctx.gpr[3]._u32[0]=cp;ctx.gpr[4]._u32[0]=dp;
        xrd_c281_plan p;if(!xrd_c281_prepare(&p,ls+io,ls+cache,0))return 1;
        #if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
        const spu_job_abi abi={3,0,0,0,0x3ff10};
        SPU_CAP_BEGIN(&ctx,image,(uint32_t)bytes,0x50000,256,dp,cp,0,&abi);
#endif
        if(!run())return 1;
        SPU_CAP_END(&ctx,1,1,0,0,0,0);
        event=0;int rc=xrd_c281_execute(&p,nr,nw,NULL);
        if(rc||event!=n){fprintf(stderr,"DMA mismatch test=%u\n",test);return 1;}
        transfers+=n;
        if(memcmp(guest,expected,sizeof guest)){
            if(!mismatched){fprintf(stderr,"test=%u count=%u rc=%d event=%u n=%u\n",test,count,rc,event,n);
            for(unsigned j=0;j<16*count;j+=4)if(r32(guest+dst+j)!=r32(expected+dst+j)){fprintf(stderr,"first mismatch off=%x got=%08x expected=%08x\n",j,r32(guest+dst+j),r32(expected+dst+j));break;}}++mismatched;
        }else{++matched;
        }
    }
    printf("2048 cases, %lu records, %lu matched %lu mismatched, %lu transfers\n",total,matched,mismatched,transfers);
    /* The arithmetic hypothesis must not be mistaken for a replacement. */
    return !(total==1047499&&matched==11&&mismatched==2037&&transfers==6110);
}
