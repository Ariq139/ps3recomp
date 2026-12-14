/* Offline synthetic job replay. The four supplied lifts are linked unchanged.
 * This is deliberately NOT the production scheduler, MFC or SPURS runtime. */
#include "spu_native_xrd_6e7_job24.h"
#include "spu_native_xrd_job_plan.h"
#include "spu_native_xrd_11c_ack.h"
#include "spu_job_capture.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static void (*map[SPU_LS_SIZE/4])(spu_context*);
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
static jmp_buf jb;
static unsigned long long steps;
static int result;
static spu_context ctx;
static uint8_t guest[1<<18], expected[sizeof guest], binary[SPU_LS_SIZE];
static size_t bin_size;
static uint32_t lsa, eah, eal, size, tag, mask;
#if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
uint64_t spu_workload_fingerprint(const void* data,size_t n)
{
    const uint8_t*p=data;uint64_t h=1469598103934665603ULL;
    while(n--)h=(h^*p++)*1099511628211ULL;
    return h;
}
#endif
static unsigned dma_n, event, worker_slot;
static const unsigned get_tags[4]={3,12,21,0};
static struct { uint32_t cmd, ea, size, tag; } dma[16];

void spu_ls_watch_slow(uint32_t a, int b, const uint8_t*c, uint32_t d, uint32_t e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; abort(); }
void spu_register_function(uint32_t a, void(*f)(spu_context*))
{ if (a>=SPU_LS_SIZE || a%4) abort(); map[a/4]=f; }
void spu_img_restore(spu_context*c,int32_t i) { c->image_id=i; }
void spu_halt(spu_context*c)
{
    fprintf(stderr,"halt pc=%05x status=%x stop=%x\n",c->pc,c->status,c->stop_code);
    result=-1; longjmp(jb,1);
}
void spu_stop(spu_context*c) { spu_halt(c); }
void spu_indirect_branch(spu_context*c)
{
    uint32_t pc=c->pc&SPU_LS_MASK;
    if (pc==0x3ff00) { result=0; longjmp(jb,1); }
    if (pc%4 || !map[pc/4]) spu_halt(c);
    map[pc/4](c);
}
static void step(spu_context*c)
{
    if (++steps>100000) spu_halt(c);
    void(*fn)(spu_context*)=g_spu_trampoline_fn;
    g_spu_trampoline_fn=0;
    if (fn) fn(c); else spu_indirect_branch(c);
}
void spu_drain_call(spu_context*c,uint32_t ret)
{ while ((c->pc&SPU_LS_MASK)!=ret) step(c); g_spu_trampoline_fn=0; }

/* Only successful synchronous ordinary GET/PUT, tag mask/status and a
 * deterministic decrementer are modeled. Fail loudly on any other operation. */
void spu_wrch(spu_context*c,uint32_t ch,u128 v)
{
    uint32_t x=v._u32[0];
    SPU_CAP_CHANNEL(c,1,ch,x);
    switch (ch) {
    case MFC_LSA: lsa=c->mfc_lsa=x; break;
    case MFC_EAH: eah=c->mfc_eah=x; break;
    case MFC_EAL: eal=c->mfc_eal=x; break;
    case MFC_Size: size=c->mfc_size=x; break;
    case MFC_TagID: tag=c->mfc_tag=x; break;
    case MFC_WrTagMask: mask=c->mfc_tag_mask=x; break;
    case MFC_WrTagUpdate: if (x>2) spu_halt(c); break;
    case MFC_Cmd:
        if (dma_n>=16 || eah || eal>sizeof guest || size>sizeof guest-eal ||
            lsa>SPU_LS_SIZE || size>SPU_LS_SIZE-lsa || !size || size>16384 ||
            ((lsa^eal)&15) || (size>=16 && size%16)) spu_halt(c);
        dma[dma_n].cmd=x; dma[dma_n].ea=eal;
        dma[dma_n].size=size; dma[dma_n++].tag=tag;
        if (x==0x40) memcpy(c->ls+lsa,guest+eal,size);
        else if (x==0x20) memcpy(guest+eal,c->ls+lsa,size);
        else spu_halt(c);
        SPU_CAP_TRANSFER(c,x,lsa,eal,size,c->ls+lsa);
        SPU_CAP_CMD_DONE(c);
        break;
    default: spu_halt(c);
    }
}
u128 spu_rdch(spu_context*c,uint32_t ch)
{
    u128 v={0};
    if (ch==MFC_RdTagStat) v._u32[0]=mask;
    else if (ch!=SPU_RdDec) spu_halt(c);
    SPU_CAP_CHANNEL(c,2,ch,v._u32[0]);
    return v;
}
void p5_job_11C79FF8_spu_recomp_register(void);
void p5_job_11C79FF8_spu_func_00000000(spu_context*);
void p5_job_6E7DE3E6_spu_recomp_register(void);
void p5_job_6E7DE3E6_spu_func_00000000(spu_context*);
void p5_job_3459B086_spu_recomp_register(void);
void p5_job_3459B086_spu_func_00000000(spu_context*);
void p5_job_A96F7BFC_spu_recomp_register(void);
void p5_job_A96F7BFC_spu_func_00000000(spu_context*);

static int native_read(void *u,uint32_t ea,void *dst,uint32_t bytes)
{
    (void)u;
    if (event>=dma_n || dma[event].cmd!=0x40 || dma[event].tag!=get_tags[worker_slot] ||
        dma[event].ea!=ea || dma[event].size!=bytes ||
        ea>sizeof expected || bytes>sizeof expected-ea) return -1;
    ++event; memcpy(dst,expected+ea,bytes); return 0;
}
static int native_write(void *u,uint32_t ea,const void *src,uint32_t bytes)
{
    (void)u;
    if (event>=dma_n || dma[event].cmd!=0x20 || dma[event].tag!=worker_slot ||
        dma[event].ea!=ea || dma[event].size!=bytes ||
        ea>sizeof expected || bytes>sizeof expected-ea) return -1;
    ++event; memcpy(expected+ea,src,bytes); return 0;
}
static void be16(uint8_t*p,uint16_t x) { p[0]=x>>8; p[1]=x; }
#define be32 xrd6_store_be_word
static uint32_t rng=0x9517eab3;
static uint32_t random_word(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
static uint32_t bits(float f) { uint32_t u; memcpy(&u,&f,4); return u; }
#define PARAM 0x30000u
#define CACHE 0x31000u
#define SRC 0x10000u
#define DST 0x20000u
#define MAX_N 1024
static uint32_t mat[16];
#define PALETTE (CACHE+0x400u)
#define PALETTE_MATRICES 256u
static uint32_t palette[PALETTE_MATRICES*16];
#define DESC_EA 0x37000u
#define IMAGE_EA 0x38000u
static uint8_t descriptor[256];
static unsigned stage_reads,expected_stage_reads,deny_range;
static xrd_native_plan plan;
static int replay_range(void *u,uint32_t ea,uint32_t bytes,int writing)
{
    (void)u;(void)writing;
    return !deny_range && ea<=sizeof expected && bytes<=sizeof expected-ea;
}
static int replay_stage_read(void *u,uint32_t ea,void *dst,uint32_t bytes)
{
    (void)u;
    unsigned i=stage_reads++;
    if(i>=expected_stage_reads||!replay_range(NULL,ea,bytes,0))return -1;
    const uint32_t want_ea=i==0?CACHE:i==1&&expected_stage_reads==3?PALETTE:PARAM;
    const uint32_t want_size=i==0?64:i==1&&expected_stage_reads==3?sizeof palette:256;
    if(ea!=want_ea||bytes!=want_size)return -1;
    memcpy(dst,expected+ea,bytes);return 0;
}
static void make_descriptor(int image)
{
    memset(descriptor,0,sizeof descriptor);
    be32(descriptor+4,IMAGE_EA);
    be16(descriptor+8,bin_size/16);be16(descriptor+0xa,8);
    be32(descriptor+0x14,256);be32(descriptor+0x18,24576);
    be16(descriptor+0x1c,8192/16);be16(descriptor+0x1e,32768/16);
    be32(descriptor+0x24,image==20489?16:8);
    be32(descriptor+0x30,256);be32(descriptor+0x34,PARAM);
    be32(descriptor+0x38,64);be32(descriptor+0x3c,CACHE);
    if(image==20489){be32(descriptor+0x40,sizeof palette);be32(descriptor+0x44,PALETTE);}
}


/* Synthetic descriptor/context using the runner's 1024-byte region alignment.
 * Not a capture from a running title. */
static void stage(int image)
{
    spu_context_init(&ctx,0); memcpy(ctx.ls,binary,bin_size);
    uint32_t cp=0x3fbc0,dp=0x3fc00,io=(bin_size+1023)&~1023u;
    uint32_t outls=io+1024,scratch=outls+24576,stack_top=scratch+32768+8192,cache=stack_top;
    memcpy(ctx.ls+cache,guest+xrd6_be_word(descriptor+0x3c),64);
    if (image==20489) {
        memcpy(ctx.ls+cache+1024,guest+xrd6_be_word(descriptor+0x44),sizeof palette);
        be32(ctx.ls+cp+8,cache+1024);
    }
    memcpy(ctx.ls+io,guest+xrd6_be_word(descriptor+0x34),256);
    be32(ctx.ls+cp,io); be32(ctx.ls+cp+4,cache);
    be32(ctx.ls+cp+0x14,0x20000000|(cp+0x30));
    be16(ctx.ls+cp+0x18,1); be16(ctx.ls+cp+0x1a,image==20489?2:1);
    be32(ctx.ls+cp+0x1c,outls); be32(ctx.ls+cp+0x20,scratch);
    be32(ctx.ls+cp+0x24,worker_slot); be32(ctx.ls+cp+0x34,0x3ff10);
    memcpy(ctx.ls+dp,descriptor,sizeof descriptor);
    be32(ctx.ls+cp+0x2c,DESC_EA);
    ctx.gpr[0]._u32[0]=0x3ff00; ctx.gpr[1]._u32[0]=stack_top-32;
    ctx.gpr[1]._u32[1]=8192-32; ctx.gpr[3]._u32[0]=cp; ctx.gpr[4]._u32[0]=dp;
    ctx.image_id=image; ctx.spurs_job_services=1;
    memset(ctx.ls+0x170,0,16); memset(ctx.ls+0x1c0,0,16); memset(ctx.ls+0x210,0,16);
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
}
static int run(int image)
{
    steps=dma_n=lsa=eah=eal=size=tag=mask=0; result=-2;
    if (!setjmp(jb)) {
        g_spu_trampoline_fn=image==103?p5_job_11C79FF8_spu_func_00000000:
                            image==20483?p5_job_6E7DE3E6_spu_func_00000000:
                            image==20484?p5_job_3459B086_spu_func_00000000:
                                         p5_job_A96F7BFC_spu_func_00000000;
        while (1) step(&ctx);
    }
    return result;
}
static uint64_t ns(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) abort();
    return (uint64_t)t.tv_sec*1000000000u+t.tv_nsec;
}
/* Image 103 is the deferred graphics worker, not a vertex-format variant.
 * This fixture only establishes the flag-publication branch C340/C390. */
static int test11c(uint64_t fp)
{
    p5_job_11C79FF8_spu_recomp_register();
    const uint32_t cp=0x3fbc0,dp=0x3fc00,io=(bin_size+1023)&~1023u;
    memset(descriptor,0,sizeof descriptor);
    be32(descriptor+4,IMAGE_EA);be16(descriptor+8,bin_size/16);be16(descriptor+10,16);
    be32(descriptor+0x14,256);be16(descriptor+0x1c,512);
    be32(descriptor+0x30,192);be32(descriptor+0x34,PARAM);
    be32(descriptor+0x38,64);be32(descriptor+0x3c,CACHE);
    const spu_native_job_invocation invocation={fp,binary,(uint32_t)bin_size,DESC_EA,
        descriptor,sizeof descriptor,103};
    xrd11c_ack_plan ack;
    for(unsigned test=0;test<1024;++test){
        worker_slot=test%32;
        const uint32_t flag=random_word()|1u,base=SRC+16*(random_word()%2048);
        memset(guest,0xcd,sizeof guest);memset(guest+PARAM,0,192);memset(guest+CACHE,0,64);
        be32(guest+PARAM+0x14,1);be32(guest+PARAM+0xbc,flag);be32(guest+CACHE,base);
        memcpy(expected,guest,sizeof guest);
        spu_context_init(&ctx,0);ctx.image_id=103;ctx.spurs_job_services=1;
        memcpy(ctx.ls,binary,bin_size);memcpy(ctx.ls+dp,descriptor,sizeof descriptor);
        memcpy(ctx.ls+io,guest+PARAM,192);memcpy(ctx.ls+io+192,guest+CACHE,64);
        be32(ctx.ls+cp,io);be32(ctx.ls+cp+0x14,0x2003fb80);be16(ctx.ls+cp+0x18,2);
        be32(ctx.ls+cp+0x1c,io+1024);be32(ctx.ls+cp+0x20,io+1024);
        be32(ctx.ls+cp+0x24,worker_slot);be32(ctx.ls+cp+0x2c,DESC_EA);
        be32(ctx.ls+0x3fb84,0x3ff10);
        ctx.gpr[0]._u32[0]=0x3ff00;ctx.gpr[1]._u32[0]=io+1024+8192-32;
        ctx.gpr[1]._u32[1]=8192-32;ctx.gpr[3]._u32[0]=cp;ctx.gpr[4]._u32[0]=dp;
        g_spu_ls_rdiag=g_spu_ls_wdiag=0;
        if(!xrd11c_ack_prepare(&ack,&invocation,ctx.ls,cp,1,worker_slot,0x3fb80,0x3fb84,0x3ff10))return 1;
#if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
        const spu_job_abi abi={1,worker_slot,0x3fb80,0x3fb84,0x3ff10};
        SPU_CAP_BEGIN(&ctx,binary,(uint32_t)bin_size,DESC_EA,sizeof descriptor,dp,cp,0,&abi);
#endif
        if(run(103))return 1;
        SPU_CAP_END(&ctx,1,1,0,0,0,0);
        event=0;
        if(dma_n!=1||ack.ea!=base+188||ack.value!=(flag&~1u)||
           xrd11c_ack_execute(&ack,native_write,NULL)||event!=dma_n||memcmp(guest,expected,sizeof guest)){
            fprintf(stderr,"103 ack mismatch test=%u tag=%u dma=%u event=%u\n",test,worker_slot,dma_n,event);return 1;
        }
        /* Unsupported command/ABI variations must decline before any PUT. */
        memcpy(ctx.ls+io,expected+PARAM,192);memcpy(ctx.ls+io+192,expected+CACHE,64);
        if(xrd11c_ack_prepare(&ack,&invocation,ctx.ls,cp,1,32,0x3fb80,0x3fb84,0x3ff10))return 1;
        ctx.ls[io+0x34]=1;
        if(xrd11c_ack_prepare(&ack,&invocation,ctx.ls,cp,1,worker_slot,0x3fb80,0x3fb84,0x3ff10))return 1;
        ctx.ls[io+0x34]=0;ctx.ls[io+192+0x3d]=1;
        if(xrd11c_ack_prepare(&ack,&invocation,ctx.ls,cp,1,worker_slot,0x3fb80,0x3fb84,0x3ff10))return 1;
        ctx.ls[io+192+0x3d]=0;be32(ctx.ls+io+192,0xfffffff0u);
        if(xrd11c_ack_prepare(&ack,&invocation,ctx.ls,cp,1,worker_slot,0x3fb80,0x3fb84,0x3ff10))return 1;
    }
    puts("103: 1024 flag-publication cases matched, including all 32 DMA tags; not the full graphics workload");
    return 0;
}
int main(int argc,char**argv)
{
    if (argc!=3) return 2;
    int image=atoi(argv[2]);
    if (image!=20483 && image!=20489 && image!=20484 && image!=103) return 2;
    FILE*f=fopen(argv[1],"rb"); if (!f) return 2;
    bin_size=fread(binary,1,sizeof binary,f); fclose(f);
    uint64_t fp=1469598103934665603ULL;
    for (size_t i=0;i<bin_size;i++) fp=(fp^binary[i])*1099511628211ULL;
    if(image==103){if(fp!=UINT64_C(0x11C79FF8C1948A26)||bin_size!=55824)return 2;return test11c(fp);}
    if (fp!=(image==20483?0x6E7DE3E6FC4F280FULL:image==20484?0x3459B0866D6A73E2ULL:0xA96F7BFCEB376D57ULL) ||
        bin_size!=(image==20489?29408:26592)) return 2;
    if (image==20483) p5_job_6E7DE3E6_spu_recomp_register();
    else if (image==20484) p5_job_3459B086_spu_recomp_register();
    else p5_job_A96F7BFC_spu_recomp_register();
    make_descriptor(image);
    const spu_native_job_invocation invocation={fp,binary,(uint32_t)bin_size,DESC_EA,descriptor,sizeof descriptor,image};
    expected_stage_reads=image==20489?3:2;
    unsigned long total=0; uint64_t ref_ns=0,native_ns=0;
    for (unsigned test=0;test<2048u;test++) {
        const unsigned edges[]={1,2,3,4,5,6,7,8,337,338,339,340,341,342,343,679,680,681,682,683,1019,1020,1021,1022,1023,1024};
        const unsigned edgesA[]={1,2,3,4,5,6,7,8,277,278,279,280,281,282,283,559,560,561,562,563,839,840,841,842,843,1024};
        unsigned n=image==20483 && test<sizeof edges/sizeof *edges?edges[test]:
            image!=20483 && test<sizeof edgesA/sizeof *edgesA?edgesA[test]:1+random_word()%MAX_N;
        worker_slot=test%4; const uint32_t dst=(test&4)?SRC:DST; memset(guest,0xcd,sizeof guest); memset(guest+PARAM,0,256);
        for (unsigned i=0;i<16;i++) mat[i]=bits(i%5==0?1.0f:0.0f);
        if (test%4!=0) for (unsigned i=0;i<16;i++)
            mat[i]=bits(((int32_t)(random_word()%4097)-2048)/1024.0f);
        for (unsigned i=0;i<16;i++) {
            be32(guest+PARAM+4*i,mat[i]); be32(guest+CACHE+4*i,bits(i%5==0?1.0f:0.0f));
        }
        be32(guest+PARAM+0x40,SRC); be32(guest+PARAM+0x44,dst);
        const unsigned words=image==20483?6:7, format=words*4*0x10001u;
        be32(guest+PARAM+0x5c,n); be32(guest+PARAM+0x60,format);
        be32(guest+PARAM+0x64,format);
        const unsigned init_words=image==20489?6:words;
        for (unsigned i=0;i<n*init_words;i++) {
            uint32_t v=test?(i%init_words<3?bits((int32_t)(random_word()%4097)-2048.0f):random_word()):bits((i+1)/16.0f);
            be32(guest+SRC+4*i,v);
        }
        if (image==20489) {
            be32(guest+PARAM+0x60,0x001c001c); be32(guest+PARAM+0x64,0x001c001c);
            for(unsigned p=0;p<PALETTE_MATRICES;p++) for(unsigned k=0;k<16;k++) {
                uint32_t v=test>=768?random_word():bits(test%4==0?(k%5==0?1.0f:0.0f):
                    ((int32_t)(random_word()%4097)-2048)/1024.0f);
                palette[p*16+k]=v; be32(guest+PALETTE+p*64+k*4,v);
            }
            for(unsigned i=0;i<n;i++) {
                uint8_t *v=guest+SRC+28*i;
                for(unsigned k=0;k<3;k++)be32(v+4*k,bits(((int32_t)(random_word()%4097)-2048)/16.0f));
                be32(v+12,random_word()); be32(v+16,random_word());
                if(test<512){
                    unsigned left=255;
                    for(unsigned z=0;z<3;++z){v[20+z]=random_word()%(left+1);left-=v[20+z];}
                    v[23]=left;
                }else for(unsigned z=0;z<4;++z)v[20+z]=random_word()&255;
                for(unsigned z=0;z<4;++z)v[24+z]=random_word()%PALETTE_MATRICES;
            }
        }
        memcpy(expected,guest,sizeof guest);
        uint64_t start=ns(); stage(image);
#if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
        /* Test-only capture of the synthetic reference; never title evidence. */
        const spu_job_abi abi={3,worker_slot,0,0,0x3ff10};
        SPU_CAP_BEGIN(&ctx,binary,(uint32_t)bin_size,DESC_EA,sizeof descriptor,
                      0x3fc00,0x3fbc0,worker_slot,&abi);
#endif
        if (run(image)) return 1;
        SPU_CAP_END(&ctx,1,1,0,0,0,0);
        ref_ns+=ns()-start;
        event=stage_reads=0; start=ns();
        if(!xrd_native_prepare(&plan,&invocation,worker_slot,replay_range,replay_stage_read,NULL)||
           stage_reads!=expected_stage_reads||plan.get_tag!=get_tags[worker_slot]||plan.put_tag!=worker_slot){
            fprintf(stderr,"prepare failed image=%d test=%u stage=%u\n",image,test,stage_reads);return 1;
        }
        int rc=xrd_native_execute(&plan,native_read,native_write,NULL);
        native_ns+=ns()-start;
        if (rc || event!=dma_n || memcmp(guest,expected,sizeof guest)) {
            fprintf(stderr,"mismatch image=%d test=%u n=%u event=%u dma=%u rc=%d\n",image,test,n,event,dma_n,rc);
            return 1;
        }
        total+=n;
    }
    printf("image %d: %u synthetic differential cases passed, %lu compared vertices\n",image,2048u,total);
    printf("isolated stage+lift %.3f ms; native model %.3f ms (not gameplay)\n",ref_ns/1e6,native_ns/1e6);
    if (image==20483) {
        event=0;
        if (!xrd6_job24(SRC,DST,0,mat,native_read,native_write,NULL) || event ||
            !xrd6_job24(SRC,SRC+8160,340,mat,native_read,native_write,NULL) || event ||
            !xrd6_job24(0xffffe010u,DST,340,mat,native_read,native_write,NULL) || event) return 1;
    } else if(image==20484) {
        event=0;
        if(!xrd6_job(SRC,DST,0,28,mat,native_read,native_write,NULL)||event||
           !xrd6_job(SRC,SRC+7840,280,28,mat,native_read,native_write,NULL)||event||
           !xrd6_job(0xffffe010u,DST,280,28,mat,native_read,native_write,NULL)||event||
           !xrd6_job(SRC,DST,4,32,mat,native_read,native_write,NULL)||event)return 1;
    } else {
        event=0;
        if(!xrdA_job28(SRC,DST,0,palette,PALETTE_MATRICES,native_read,native_write,NULL)||event||
           !xrdA_job28(SRC,SRC+7840,280,palette,PALETTE_MATRICES,native_read,native_write,NULL)||event||
           !xrdA_job28(0xffffe010u,DST,280,palette,PALETTE_MATRICES,native_read,native_write,NULL)||event)return 1;
        uint32_t invalid[28]={0},sentinel[28];
        memset(sentinel,0xcd,sizeof sentinel); invalid[27]=16;
        if(!xrdA_vertex28(sentinel,invalid,palette,16,4))return 1;
        for(unsigned i=0;i<28;++i)if(sentinel[i]!=0xcdcdcdcdu)return 1;
    }
    /* Negative preflight: no native DMA callback may run on a decline. */
    event=stage_reads=0;
    if(xrd_native_prepare(&plan,&invocation,4,replay_range,replay_stage_read,NULL)||stage_reads||event)return 1;
    descriptor[0x10]=1;
    if(xrd_native_prepare(&plan,&invocation,0,replay_range,replay_stage_read,NULL)||stage_reads||event)return 1;
    descriptor[0x10]=0;deny_range=1;
    if(xrd_native_prepare(&plan,&invocation,0,replay_range,replay_stage_read,NULL)||stage_reads||event)return 1;
    deny_range=0;expected[PARAM+0x54]=1;
    if(xrd_native_prepare(&plan,&invocation,0,replay_range,replay_stage_read,NULL)||
       stage_reads!=expected_stage_reads||event)return 1;
    expected[PARAM+0x54]=0;stage_reads=0;
    be32(expected+PARAM+0x60,0x00200020);
    if(xrd_native_prepare(&plan,&invocation,0,replay_range,replay_stage_read,NULL)||
       stage_reads!=expected_stage_reads||event)return 1;
    puts("strict descriptor preflight rejection checks passed");
    return 0;
}
