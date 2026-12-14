#include "spu_native_xrd_b607_transform.h"
#include "spu_job_capture.h"
#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
#include <stdint.h>
#if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
uint64_t spu_workload_fingerprint(const void* data,size_t n)
{
    const uint8_t*p=data;uint64_t h=1469598103934665603ULL;
    while(n--)h=(h^*p++)*1099511628211ULL;
    return h;
}
#endif
static spu_context ctx;
static void (*map[SPU_LS_SIZE/4])(spu_context*);
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
static jmp_buf jb;
static unsigned steps, n, event;
static unsigned reads, writes;
static struct {uint32_t cmd,ea,size,tag;} dma[64];
static int ok;
static uint8_t guest[1<<20], expected[sizeof guest], image[SPU_LS_SIZE];
/* Minimal synchronous reference runtime. Reject everything outside the
 * observed ordinary GET/PUT and completed-tag behavior; no live VM. */
void spu_ls_watch_slow(uint32_t a,int b,const uint8_t*c,uint32_t d,uint32_t e)
{ (void)a;(void)b;(void)c;(void)d;(void)e;abort(); }
void spu_register_function(uint32_t a,void(*f)(spu_context*))
{ if(a>=SPU_LS_SIZE||a%4)abort();map[a/4]=f; }
void spu_img_restore(spu_context*c,int32_t i){c->image_id=i;}
void spu_halt(spu_context*c)
{
    fprintf(stderr,"halt pc=%05x status=%x stop=%x\n",c->pc,c->status,c->stop_code);
    ok=0;longjmp(jb,1);
}
void spu_stop(spu_context*c){spu_halt(c);}
void spu_indirect_branch(spu_context*c)
{
    uint32_t pc=c->pc&SPU_LS_MASK;
    if(pc==0x3ff00){ok=1;longjmp(jb,1);}
    if(pc==0x3ff10||pc%4||!map[pc/4])spu_halt(c);
    map[pc/4](c);
}
static void step(spu_context*c)
{
    if(++steps>100000)spu_halt(c);
    void(*f)(spu_context*)=g_spu_trampoline_fn;g_spu_trampoline_fn=0;
    if(f)f(c);else spu_indirect_branch(c);
}
void spu_drain_call(spu_context*c,uint32_t ret)
{ while((c->pc&SPU_LS_MASK)!=ret)step(c);g_spu_trampoline_fn=0; }
void spu_wrch(spu_context*c,uint32_t ch,u128 v)
{
    uint32_t x=v._u32[0];
    SPU_CAP_CHANNEL(c,1,ch,x);
    switch(ch){
    case MFC_LSA:c->mfc_lsa=x;break;
    case MFC_EAH:c->mfc_eah=x;break;
    case MFC_EAL:c->mfc_eal=x;break;
    case MFC_Size:c->mfc_size=x;break;
    case MFC_TagID:c->mfc_tag=x;break;
    case MFC_WrTagMask:c->mfc_tag_mask=x;break;
    case MFC_WrTagUpdate:if(x>2)spu_halt(c);break;
    case MFC_Cmd:{
        unsigned l=c->mfc_lsa,a=c->mfc_eal,z=c->mfc_size;
        if(n>=64||a<0x10000||a>=sizeof guest||z>sizeof guest-a||
           l>=SPU_LS_SIZE||z>SPU_LS_SIZE-l||!z||z>16384||c->mfc_eah||
           c->mfc_tag>=32||((l^a)&15)||(z>=16&&(z&15)))spu_halt(c);
        dma[n].cmd=x;dma[n].ea=a;dma[n].size=z;dma[n++].tag=c->mfc_tag;
        if(x==0x40)memcpy(c->ls+l,guest+a,z);
        else if(x==0x20)memcpy(guest+a,c->ls+l,z);
        else spu_halt(c);
        SPU_CAP_TRANSFER(c,x,l,a,z,c->ls+l);
        SPU_CAP_CMD_DONE(c);
        break;
    }
    default:fprintf(stderr,"unknown write %u\n",ch);spu_halt(c);
    }
}
u128 spu_rdch(spu_context*c,uint32_t ch)
{
    if(ch==MFC_RdTagStat){SPU_CAP_CHANNEL(c,2,ch,c->mfc_tag_mask);return spu_make_preferred_u32(c->mfc_tag_mask);}
    spu_halt(c);return spu_make_preferred_u32(0);
}
uint32_t spu_rchcnt(spu_context*c,uint32_t ch){(void)ch;spu_halt(c);return 0;}
void p5_job_B60721C9_spu_recomp_register(void);
void p5_job_B60721C9_spu_func_00000000(spu_context*);
#define w32 xrd_b607_store32
static void w16(uint8_t*p,uint32_t v){p[0]=v>>8;p[1]=v;}
#define r32 xrd_b607_be32
static int check(uint32_t cmd,uint32_t ea,uint32_t bytes,unsigned tag)
{ if(event>=n||dma[event].cmd!=cmd||dma[event].ea!=ea||dma[event].size!=bytes||dma[event].tag!=tag)return -1;++event;return 0; }
static int native_read(void *u,uint32_t ea,void *dst,uint32_t bytes)
{ (void)u;unsigned tag=event==0?3:4;if(check(0x40,ea,bytes,tag))return -1;memcpy(dst,expected+ea,bytes);return 0; }
static int native_write(void *u,uint32_t ea,const void *src,uint32_t bytes)
{ (void)u;unsigned tag=event==4?0:6;if(check(0x20,ea,bytes,tag))return -1;memcpy(expected+ea,src,bytes);return 0; }
static uint32_t rng=0x7c941103u;
static uint32_t random_word(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static uint32_t bits(float f){uint32_t v;memcpy(&v,&f,4);return v;}
static int reject_read(void *u,uint32_t ea,void *dst,uint32_t bytes)
{ (void)u;(void)ea;++reads;memset(dst,1,bytes);return 0; }
static int reject_write(void *u,uint32_t ea,const void *src,uint32_t bytes)
{ (void)u;(void)ea;(void)src;(void)bytes;++writes;return -1; }
static int run(void)
{ ok=0;steps=n=0;if(!setjmp(jb)){g_spu_trampoline_fn=p5_job_B60721C9_spu_func_00000000;while(1)step(&ctx);}return ok; }
int main(int argc,char**argv)
{
    if(argc!=2)return 2;
    FILE*f=fopen(argv[1],"rb");if(!f)return 2;
    size_t bytes=fread(image,1,sizeof image,f);
    if(ferror(f)){fclose(f);return 2;}fclose(f);
    uint64_t hash=1469598103934665603ULL;
    for(size_t i=0;i<bytes;++i)hash=(hash^image[i])*1099511628211ULL;
    if(bytes!=18320||hash!=UINT64_C(0xB60721C9C1AA64F2))return 2;
    const unsigned cp=0x3fbc0,dp=0x3fc00,io=(bytes+1023)&~1023u,st=io+1024,control=0x30000;
    p5_job_B60721C9_spu_recomp_register();g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    for(unsigned test=0;test<2048;++test){
        const uint32_t base=0x10000+16*(random_word()%2048),flag=test&1?4:20;
        memset(guest,0xcd,sizeof guest);memset(guest+control,0,192);memset(guest+0x30100,0,112);
        w32(guest+control+0x14,1);w32(guest+control+0xbc,flag);
        w32(guest+0x30100+32,control);w32(guest+0x30100+36,base);
        memset(guest+base+192,0,16);
        for(unsigned j=0;j<12;++j)w32(guest+base+144+4*j,test>=1536?random_word():bits(((int32_t)(random_word()%4097)-2048)/1024.0f));
        memcpy(expected,guest,sizeof guest);
        spu_context_init(&ctx,0);ctx.image_id=20493;ctx.spurs_job_services=1;
        memcpy(ctx.ls,image,bytes);uint8_t*ls=ctx.ls;
        w32(ls+cp,io);w32(ls+cp+0x14,0x2003fbf0);w16(ls+cp+0x18,2);
        w32(ls+cp+0x1c,st);w32(ls+cp+0x20,st);w32(ls+cp+0x2c,0x20000);w32(ls+cp+0x34,0x3ff10);
        w32(ls+dp+4,0x40000);w16(ls+dp+8,bytes/16);w16(ls+dp+10,16);w32(ls+dp+0x14,512);w16(ls+dp+0x1c,512);
        w32(ls+dp+0x30,192);w32(ls+dp+0x34,control);w32(ls+dp+0x38,112);w32(ls+dp+0x3c,0x30100);
        memcpy(ls+io,guest+control,192);memcpy(ls+io+192,guest+0x30100,112);
        memset(ls+0x170,0,16);memset(ls+0x1c0,0,16);memset(ls+0x210,0,16);
        ctx.gpr[0]._u32[0]=0x3ff00;ctx.gpr[1]._u32[0]=st+8192-32;ctx.gpr[1]._u32[1]=8192-32;
        ctx.gpr[3]._u32[0]=cp;ctx.gpr[4]._u32[0]=dp;
        xrd_b607_plan p;
        if(!xrd_b607_prepare_snapshot(&p,hash,(uint32_t)bytes,0x20000,ls,dp,256,cp,3,0,0,0,0x3ff10))return 1;
        if(xrd_b607_prepare_snapshot(&p,hash,(uint32_t)bytes,0x20000,ls,dp,256,cp,3,1,0,0,0x3ff10))return 1;
        ls[dp+0x10]=1;
        if(xrd_b607_prepare_snapshot(&p,hash,(uint32_t)bytes,0x20000,ls,dp,256,cp,3,0,0,0,0x3ff10))return 1;
        ls[dp+0x10]=0;ls[io+192+92]=1;
        if(xrd_b607_prepare_snapshot(&p,hash,(uint32_t)bytes,0x20000,ls,dp,256,cp,3,0,0,0,0x3ff10))return 1;
        ls[io+192+92]=0;
#if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
        const spu_job_abi abi={3,0,0,0,0x3ff10};
        SPU_CAP_BEGIN(&ctx,image,(uint32_t)bytes,0x20000,256,dp,cp,0,&abi);
#endif
        if(!run())return 1;
        SPU_CAP_END(&ctx,1,1,0,0,0,0);
        event=0;int rc=xrd_b607_execute(&p,native_read,native_write,NULL);
        if(rc||n!=5||event!=n||memcmp(guest,expected,sizeof guest)){
            fprintf(stderr,"case %u mismatch rc=%d event=%u n=%u\n",test,rc,event,n);
            for(unsigned j=0;j<64;j+=4)fprintf(stderr,"%02x %08x %08x\n",j,r32(guest+base+80+j),r32(expected+base+80+j));return 1;
        }
    }
    /* Unknown dependency metadata must fail before any publication. */
    xrd_b607_plan p={0x10000,0x30000,4};
    if(!xrd_b607_execute(&p,reject_read,reject_write,NULL)||reads!=1||writes)return 1;
    uint8_t a[192]={0},b[112]={0};
    w32(a+0x14,1);w32(a+0xbc,4);w32(b+0x20,0x30000);w32(b+0x24,0xfffffff0u);
    if(xrd_b607_prepare(&p,a,sizeof a,b,sizeof b,0))return 1;
    w32(b+0x24,0x30000);
    if(xrd_b607_prepare(&p,a,sizeof a,b,sizeof b,0))return 1;
    w32(b+0x24,0x10001);
    if(xrd_b607_prepare(&p,a,sizeof a,b,sizeof b,0))return 1;
    w32(b+0x24,0x10000);w32(a+0xbc,0);
    if(xrd_b607_prepare(&p,a,sizeof a,b,sizeof b,0))return 1;
    puts("2048 B607 transform-publication cases matched (10240 ordered DMA events); decline checks passed");
    return 0;
}
