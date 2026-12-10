/* Replay a trusted local SPURCAP1 capture with unmodified archive lifts.
 * Recorded reads are the oracle, not a live VM; writes must match the oracle.
 * No production memory, scheduling, reservation, or completion effects. */
#include "spu_native_xrd_b607_transform.h"
#ifndef XRD_REPLAY_B607_ONLY
#include "spu_native_xrd_job_plan.h"
#include "spu_native_xrd_11c_ack.h"
#endif
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

enum { HEADER=160, GPRS=2048, INITIAL=HEADER+GPRS+SPU_LS_SIZE, MAX_FILE=8*1024*1024 };
static uint8_t raw[MAX_FILE+1], image[SPU_LS_SIZE+1];
static size_t length, cursor;
static unsigned consumed, events;
static uint32_t h[38];
static const uint8_t *initial, *desc;
static spu_context ctx;
#ifndef XRD_REPLAY_B607_ONLY
static xrd_native_plan plan;
#endif
static void (*map[SPU_LS_SIZE/4])(spu_context*);
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
static jmp_buf jb;
static unsigned steps;
static int success;
static uint32_t le(const uint8_t*p)
{ return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static size_t read_file(const char*path,uint8_t*buf,size_t cap)
{ FILE*f=fopen(path,"rb");if(!f)return 0;size_t n=fread(buf,1,cap,f);if(ferror(f))n=0;fclose(f);return n; }
static void fail(const char*why)
{ fprintf(stderr,"reference mismatch: event=%u pc=%05x: %s\n",consumed,ctx.pc,why);success=0;longjmp(jb,1); }
/* Bounds are checked here as well as by the Python reader. */
static const uint8_t* next(void)
{
    if(consumed>=events||cursor>length||length-cursor<40)return NULL;
    const uint8_t*p=raw+cursor;uint32_t n=le(p+36),k=le(p);
    if(k<1||k>4||n>length-cursor-40||(k==4?(n!=le(p+28)||!n||n>16384):n!=0))return NULL;
    cursor+=40+n;++consumed;return p;
}
static const uint8_t* channel(uint32_t kind,uint32_t ch)
{
    const uint8_t*p=next();if(!p||le(p)!=kind||le(p+8)!=ch)fail("channel kind/number");return p;
}
static void reset_events(void){cursor=INITIAL;consumed=0;}
static int done(void){return consumed==events&&cursor==length;}
void spu_ls_watch_slow(uint32_t a,int b,const uint8_t*c,uint32_t d,uint32_t e)
{ (void)a;(void)b;(void)c;(void)d;(void)e;fail("LS watch"); }
void spu_register_function(uint32_t a,void(*f)(spu_context*))
{ if(a>=SPU_LS_SIZE||a%4)abort();map[a/4]=f; }
void spu_img_restore(spu_context*c,int32_t i){c->image_id=i;}
void spu_halt(spu_context*c){(void)c;fail("unexpected halt");}
void spu_stop(spu_context*c){spu_halt(c);}
void spu_wrch(spu_context*c,uint32_t ch,u128 v)
{
    uint32_t x=v._u32[0];const uint8_t*p=channel(1,ch);
    if(le(p+12)!=x)fail("channel write value");
    switch(ch){
    case MFC_LSA:c->mfc_lsa=x;break;
    case MFC_EAH:c->mfc_eah=x;break;
    case MFC_EAL:c->mfc_eal=x;break;
    case MFC_Size:c->mfc_size=x;break;
    case MFC_TagID:c->mfc_tag=x&31;break;
    case MFC_WrTagMask:c->mfc_tag_mask=x;break;
    case MFC_WrTagUpdate:if(x>2)fail("tag update mode");break;
    case MFC_Cmd:{
        const uint32_t lsa=c->mfc_lsa&SPU_LS_MASK,n=c->mfc_size;
        if((x!=0x20&&x!=0x40)||!n||n>16384||n>SPU_LS_SIZE-lsa||
           c->mfc_eah||((lsa^c->mfc_eal)&15)||(n>=16&&(n&15))||
           le(p+16)!=lsa||le(p+20)!=c->mfc_eal||le(p+24)!=c->mfc_eah||
           le(p+28)!=n||le(p+32)!=c->mfc_tag)fail("DMA request");
        p=next();
        if(!p||le(p)!=4||le(p+8)!=x||le(p+16)!=lsa||le(p+20)!=c->mfc_eal||
           le(p+24)||le(p+28)!=n||le(p+32)!=c->mfc_tag||le(p+36)!=n)fail("DMA event");
        if(x==0x40)memcpy(c->ls+lsa,p+40,n);
        else if(memcmp(c->ls+lsa,p+40,n))fail("PUT payload");
        break;
    }
    default:fail("unsupported write channel");
    }
}
u128 spu_rdch(spu_context*c,uint32_t ch)
{
    (void)c;
    if(ch!=MFC_RdTagStat&&ch!=MFC_RdTagMask&&ch!=SPU_RdDec)fail("unsupported read channel");
    return spu_make_preferred_u32(le(channel(2,ch)+12));
}
uint32_t spu_rchcnt(spu_context*c,uint32_t ch)
{
    (void)c;
    if(ch!=MFC_Cmd&&ch!=MFC_RdTagStat)fail("unsupported count channel");
    return le(channel(3,ch)+12);
}
void spu_indirect_branch(spu_context*c)
{
    uint32_t pc=c->pc&SPU_LS_MASK;
    if(pc==0x3ff00){success=1;longjmp(jb,1);}
    if(pc==0x3ff10){
        uint32_t mask=c->mfc_tag_mask;
        spu_wrch(c,MFC_WrTagMask,spu_make_preferred_u32(UINT32_MAX));
        spu_wrch(c,MFC_WrTagUpdate,spu_make_preferred_u32(0));
        c->gpr[3]=spu_rdch(c,MFC_RdTagStat);
        spu_wrch(c,MFC_WrTagMask,spu_make_preferred_u32(mask));
        c->pc=c->gpr[0]._u32[0]&SPU_LS_MASK;return;
    }
    if(pc%4||!map[pc/4])fail("unknown indirect target");map[pc/4](c);
}
static void step(spu_context*c)
{
    if(++steps>1000000)fail("step limit");
    void(*fn)(spu_context*)=g_spu_trampoline_fn;g_spu_trampoline_fn=NULL;
    if(fn)fn(c);else spu_indirect_branch(c);
}
void spu_drain_call(spu_context*c,uint32_t ret)
{ while((c->pc&SPU_LS_MASK)!=ret)step(c);g_spu_trampoline_fn=NULL; }
void p5_job_B60721C9_spu_recomp_register(void);
void p5_job_B60721C9_spu_func_00000000(spu_context*);
#ifndef XRD_REPLAY_B607_ONLY
void p5_job_11C79FF8_spu_recomp_register(void);
void p5_job_11C79FF8_spu_func_00000000(spu_context*);
void p5_job_6E7DE3E6_spu_recomp_register(void);
void p5_job_6E7DE3E6_spu_func_00000000(spu_context*);
void p5_job_3459B086_spu_recomp_register(void);
void p5_job_3459B086_spu_func_00000000(spu_context*);
void p5_job_A96F7BFC_spu_recomp_register(void);
void p5_job_A96F7BFC_spu_func_00000000(spu_context*);

/* Staging snapshots are already captured, with addresses from the descriptor
 * and LS offsets from Context2. Do not use arbitrary addresses as host pointers. */
static int range(void*u,uint32_t ea,uint32_t n,int writing)
{ (void)u;(void)writing;return xrd_span(ea,n); }
static int stage_read(void*u,uint32_t ea,void*dst,uint32_t n)
{
    unsigned*i=u;unsigned k=(*i)++;int weighted=h[7]==29408;
    if(k>=(weighted?3u:2u))return -1;
    unsigned d=k==0?0x3c:k==1&&weighted?0x44:0x34;
    unsigned c=k==0?4:k==1&&weighted?8:0;
    uint32_t ls=xrd6_be_word(initial+h[11]+c);
    if(ea!=xrd6_be_word(desc+d)||ls>SPU_LS_SIZE||n>SPU_LS_SIZE-ls)return -1;
    memcpy(dst,initial+ls,n);return 0;
}
#endif
static const uint8_t* next_transfer(void)
{ const uint8_t*p;while((p=next())!=NULL)if(le(p)==4)return p;return NULL; }
static int compare_transfer(uint32_t cmd,uint32_t ea,void*dst,const void*src,uint32_t n,uint32_t tag)
{
    const uint8_t*p=next_transfer();
    if(!p||le(p+8)!=cmd||le(p+20)!=ea||le(p+24)||le(p+28)!=n||le(p+32)!=tag)return -1;
    if(dst)memcpy(dst,p+40,n);else if(memcmp(src,p+40,n))return -1;
    return 0;
}
#ifndef XRD_REPLAY_B607_ONLY
static int native_transfer(uint32_t cmd,uint32_t ea,void*dst,const void*src,uint32_t n)
{ return compare_transfer(cmd,ea,dst,src,n,cmd==0x40?plan.get_tag:plan.put_tag); }
static int native_read(void*u,uint32_t ea,void*dst,uint32_t n)
{ (void)u;return native_transfer(0x40,ea,dst,NULL,n); }
static int native_write(void*u,uint32_t ea,const void*src,uint32_t n)
{ (void)u;return native_transfer(0x20,ea,NULL,src,n); }
#endif
/* The recovered no-dependency B607 path has five transfers with distinct
 * tags, not the rigid/weighted vertex model's single GET and PUT tags. */
typedef struct b607_replay { unsigned transfers,dependency; } b607_replay;
static int b607_read(void*u,uint32_t ea,void*dst,uint32_t n)
{
    b607_replay*r=u;unsigned i=r->transfers++;
    if(i>1||compare_transfer(0x40,ea,dst,NULL,n,i==0?3:4))return -1;
    if(i==0)for(unsigned k=0;k<n;++k)if(((uint8_t*)dst)[k])r->dependency=1;
    return 0;
}
static int b607_write(void*u,uint32_t ea,const void*src,uint32_t n)
{
    b607_replay*r=u;unsigned i=r->transfers++;
    if(i<2||i>4)return -1;
    return compare_transfer(0x20,ea,NULL,src,n,i==4?0:6);
}
int main(int argc,char**argv)
{
    if(argc!=3)return 2;
    length=read_file(argv[1],raw,sizeof raw);
    if(length<INITIAL||length>MAX_FILE||memcmp(raw,"SPURCAP1",8))return 2;
    for(unsigned i=0;i<38;++i)h[i]=le(raw+8+4*i);
    if(h[0]!=1||h[1]!=HEADER||h[2]!=length||h[18]!=SPU_LS_SIZE||h[19]!=512||
       h[9]>1024||!h[9]||h[10]>SPU_LS_SIZE-h[9]||h[11]>SPU_LS_SIZE-64||h[20]||h[37])return 2;
    if(h[3]||h[22]!=1||h[23]!=1||h[24]!=0x3ff00||h[27]||h[28]||h[29]||h[33]||h[34]||h[35])return 4;
    uint64_t fp=(uint64_t)h[6]<<32|h[5];
    const int transform=fp==UINT64_C(0xB60721C9C1AA64F2)&&h[7]==18320;
#ifndef XRD_REPLAY_B607_ONLY
    const int weighted=fp==UINT64_C(0xA96F7BFCEB376D57)&&h[7]==29408;
    const int rigid28=fp==UINT64_C(0x3459B0866D6A73E2)&&h[7]==26592;
    const int graphics=fp==UINT64_C(0x11C79FF8C1948A26)&&h[7]==55824;
    if(!transform&&!graphics&&!weighted&&!rigid28&&(fp!=UINT64_C(0x6E7DE3E6FC4F280F)||h[7]!=26592))return 4;
#else
    if(!transform)return 4;
#endif
    if(read_file(argv[2],image,sizeof image)!=h[7])return 2;
    uint64_t hash=UINT64_C(1469598103934665603);
    for(unsigned i=0;i<h[7];++i)hash=(hash^image[i])*UINT64_C(1099511628211);
    if(hash!=fp)return 2;
    initial=raw+HEADER+GPRS;desc=initial+h[10];events=h[21];
    /* Only the documented kernel-context overlays may differ from raw image. */
    for(unsigned i=0;i<h[7];++i){
        if((h[13]&2)&&((i>=0x170&&i<0x180)||(i>=0x1c0&&i<0x1d0)||(i>=0x210&&i<0x220)))continue;
        if(initial[i]!=image[i]){fputs("staged binary differs outside kernel overlay\n",stderr);return 4;}
    }
    reset_events();for(unsigned i=0;i<events;++i)if(!next())return 2;if(!done())return 2;
    spu_context_init(&ctx,h[32]);ctx.image_id=(int)h[4];ctx.spurs_job_services=1;
    memcpy(ctx.ls,initial,SPU_LS_SIZE);
    for(unsigned r=0;r<128;++r)for(unsigned k=0;k<4;++k)ctx.gpr[r]._u32[k]=le(raw+HEADER+16*r+4*k);
    if(ctx.gpr[3]._u32[0]!=h[11]||ctx.gpr[4]._u32[0]!=h[10])return 2;
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    if(transform)p5_job_B60721C9_spu_recomp_register();
#ifndef XRD_REPLAY_B607_ONLY
    else if(graphics)p5_job_11C79FF8_spu_recomp_register();
    else if(weighted)p5_job_A96F7BFC_spu_recomp_register();
    else if(rigid28)p5_job_3459B086_spu_recomp_register();
    else p5_job_6E7DE3E6_spu_recomp_register();
#endif
    reset_events();if(!setjmp(jb)){
        if(transform)g_spu_trampoline_fn=p5_job_B60721C9_spu_func_00000000;
#ifndef XRD_REPLAY_B607_ONLY
        else g_spu_trampoline_fn=graphics?p5_job_11C79FF8_spu_func_00000000:
                            weighted?p5_job_A96F7BFC_spu_func_00000000:
                            rigid28?p5_job_3459B086_spu_func_00000000:p5_job_6E7DE3E6_spu_func_00000000;
#endif
        while(1)step(&ctx);
    }
    if(!success||!done()||ctx.status!=h[25]||ctx.stop_code!=h[26])return 1;
    puts("reference: exact channel sequence and PUT payloads matched");
    if(transform){
        xrd_b607_plan transform_plan;
        if(!xrd_b607_prepare_snapshot(&transform_plan,fp,h[7],h[8],initial,h[10],h[9],h[11],
                                      h[13],h[14],h[15],h[16],h[17]))return 3;
        b607_replay r={0};reset_events();
        int rc=xrd_b607_execute(&transform_plan,b607_read,b607_write,&r);
        if(r.dependency&&r.transfers==1&&rc)return 3; /* No publication, offline only. */
        if(rc||r.transfers!=5||next_transfer()||!done())return 1;
        puts("native: single-transform mode and all five transfers matched");return 0;
    }
#ifndef XRD_REPLAY_B607_ONLY
    /* ABI context tag, not host worker number, selects the DMA tags. */
    uint32_t selector=xrd6_be_word(initial+h[11]+0x24);
    const spu_native_job_invocation job={fp,image,h[7],h[8],desc,h[9],(int)h[4]};
    if(graphics){
        xrd11c_ack_plan ack;
        if(!xrd11c_ack_prepare(&ack,&job,initial,h[11],h[13],h[14],h[15],h[16],h[17]))return 3;
        plan.put_tag=ack.tag;reset_events();
        if(xrd11c_ack_execute(&ack,native_write,NULL)||next_transfer()||!done())return 1;
        puts("native: flag-publication mode matched; full graphics workload not replaced");return 0;
    }
    if(h[9]!=256||selector!=h[14]||h[13]!=3||h[17]!=0x3ff10)return 3;
    unsigned reads=0;
    if(!xrd_native_prepare(&plan,&job,selector,range,stage_read,&reads))return 3;
    reset_events();if(xrd_native_execute(&plan,native_read,native_write,NULL)||next_transfer()||!done()){
        fprintf(stderr,"native transfer/payload mismatch at event %u\n",consumed);return 1;
    }
    printf("native: ordered GET/PUT footprint and all PUT bytes matched (%u vertices)\n",plan.count);
    return 0;
#else
    return 4;
#endif
}
