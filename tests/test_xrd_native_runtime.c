/* Staged adapter with a mocked ordinary synchronous MFC transport.
 * Original archived lifts are linked unchanged; this is not a VM test. */
#include "spu_native_xrd_runtime.h"
#include "spu_native_xrd_job_plan.h"
#include "spu_native_xrd_identity.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#define MEM (1u<<20)
#define PARAM 0x10000u
#define CACHE 0x11000u
#define PAL 0x12000u
#define SRC 0x20000u
#define DST 0x40000u
#define DESC 0x60000u
#define IMG 0x70000u
static uint8_t guest[MEM],original[MEM],expected[MEM],image[29408],descriptor[256];
static spu_context ctx;
static void (*map[SPU_LS_SIZE/4])(spu_context*);
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
static jmp_buf jb;
static unsigned steps,ndma,fail_at,deny;
static struct event {uint32_t cmd,ea,n,tag;} trace[32],reftrace[32];
static uint32_t rng=0x10293847;
static uint32_t rnd(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static uint32_t finite_word(void){float f=(int)(rnd()%2049)-1024;f/=256;uint32_t u;memcpy(&u,&f,4);return u;}
#define w32 xrd6_store_be_word
static void w16(uint8_t*p,unsigned n){p[0]=n>>8;p[1]=n;}
int spu_xrd_native_ram(uint32_t ea,uint32_t n,int wr){(void)wr;return !deny&&n&&ea>=0x10000&&ea<MEM&&n<=MEM-ea;}
int spu_xrd_native_dma(spu_context*c,uint32_t l,uint32_t a,uint32_t n,uint32_t tag,uint32_t cmd){
    assert(ndma<32&&l<SPU_LS_SIZE&&n<=SPU_LS_SIZE-l&&((l^a)&15)==0&&spu_xrd_native_ram(a,n,cmd==MFC_PUT_CMD));
    trace[ndma++]=(struct event){cmd,a,n,tag};if(fail_at==ndma)return -1;
    if(cmd==MFC_GET_CMD)memcpy(c->ls+l,guest+a,n);else{assert(cmd==MFC_PUT_CMD);memcpy(guest+a,c->ls+l,n);}return 0;
}
void spu_ls_watch_slow(uint32_t a,int b,const uint8_t*c,uint32_t d,uint32_t e){(void)a;(void)b;(void)c;(void)d;(void)e;abort();}
void spu_register_function(uint32_t a,void(*f)(spu_context*)){assert(a<SPU_LS_SIZE&&!(a&3));map[a/4]=f;}
void spu_img_restore(spu_context*c,int32_t i){c->image_id=i;}
void spu_halt(spu_context*c){(void)c;longjmp(jb,1);}
void spu_stop(spu_context*c){c->status=SPU_STATUS_STOPPED_BY_STOP;spu_halt(c);}
void spu_indirect_branch(spu_context*c){uint32_t pc=c->pc&SPU_LS_MASK;if(pc==0x3ff00)spu_halt(c);if(pc%4||!map[pc/4]){fprintf(stderr,"bad pc %x\n",pc);abort();}map[pc/4](c);}
static void step(spu_context*c){assert(++steps<1000000);void(*f)(spu_context*)=g_spu_trampoline_fn;g_spu_trampoline_fn=0;if(f)f(c);else spu_indirect_branch(c);}
void spu_drain_call(spu_context*c,uint32_t ret){while((c->pc&SPU_LS_MASK)!=ret)step(c);g_spu_trampoline_fn=0;}
int spu_run_with_halt(spu_lifted_entry_fn f,spu_context*c){steps=0;if(!setjmp(jb)){g_spu_trampoline_fn=f;while(1)step(c);}return 1;}
void spu_wrch(spu_context*c,uint32_t ch,u128 v){uint32_t x=v._u32[0];switch(ch){case MFC_LSA:c->mfc_lsa=x;break;case MFC_EAH:c->mfc_eah=x;break;case MFC_EAL:c->mfc_eal=x;break;case MFC_Size:c->mfc_size=x;break;case MFC_TagID:c->mfc_tag=x;break;case MFC_WrTagMask:c->mfc_tag_mask=x;break;case MFC_WrTagUpdate:assert(x<=2);break;case MFC_Cmd:assert(!c->mfc_eah&&!spu_xrd_native_dma(c,c->mfc_lsa,c->mfc_eal,c->mfc_size,c->mfc_tag,x));break;default:abort();}}
u128 spu_rdch(spu_context*c,uint32_t ch){u128 v={0};if(ch==MFC_RdTagStat)v._u32[0]=c->mfc_tag_mask;else assert(ch==SPU_RdDec);return v;}
#define LIFT(n) void p5_job_##n##_spu_recomp_register(void);void p5_job_##n##_spu_func_00000000(spu_context*)
LIFT(A96F7BFC);LIFT(6E7DE3E6);LIFT(3459B086);
static void stage(unsigned size,unsigned slot,unsigned weighted){
    spu_context_init(&ctx,0);ctx.spurs_job_services=1;
    uint32_t io=(size+1023)&~1023u,scratch=io+1024+24576,cache=scratch+32768+8192;uint8_t*p=ctx.ls+0x3fbc0;
    memcpy(ctx.ls,image,size);memcpy(ctx.ls+io,guest+PARAM,256);memcpy(ctx.ls+cache,guest+CACHE,64);if(weighted)memcpy(ctx.ls+cache+1024,guest+PAL,16384);
    memcpy(ctx.ls+0x3fc00,descriptor,256);w32(p,io);w32(p+4,cache);if(weighted)w32(p+8,cache+1024);
    w32(p+0x14,0x2003fbf0);w16(p+0x18,1);w16(p+0x1a,weighted?2:1);w32(p+0x1c,io+1024);w32(p+0x20,scratch);w32(p+0x24,slot);w32(p+0x2c,DESC);w32(p+0x34,0x3ff10);
    memset(ctx.ls+0x170,0,16);memset(ctx.ls+0x1c0,0,16);memset(ctx.ls+0x210,0,16);
    ctx.gpr[0]._u32[0]=0x3ff00;ctx.gpr[1]._u32[0]=cache-32;ctx.gpr[1]._u32[1]=8192-32;ctx.gpr[3]._u32[0]=0x3fbc0;ctx.gpr[4]._u32[0]=0x3fc00;
    ndma=0;g_spu_ls_rdiag=g_spu_ls_wdiag=0;
}
int main(int argc,char**argv){
    assert(argc==4);unsigned idx=(unsigned)atoi(argv[1]);assert(idx<3);unsigned weighted=idx==0,size=weighted?29408:26592,stride=idx==1?24:28,chunk=idx==1?340:280;
    uint64_t fps[]={UINT64_C(0xA96F7BFCEB376D57),UINT64_C(0x6E7DE3E6FC4F280F),UINT64_C(0x3459B0866D6A73E2)};
    spu_lifted_entry_fn entries[]={p5_job_A96F7BFC_spu_func_00000000,p5_job_6E7DE3E6_spu_func_00000000,p5_job_3459B086_spu_func_00000000};
    void(*regs[])(void)={p5_job_A96F7BFC_spu_recomp_register,p5_job_6E7DE3E6_spu_recomp_register,p5_job_3459B086_spu_recomp_register};regs[idx]();FILE*f=fopen(argv[2],"rb");assert(f&&fread(image,1,size,f)==size&&fgetc(f)==EOF);fclose(f);
    uint8_t digest[32];xrd_sha256((const uint8_t*)"abc",3,digest);static const uint8_t abc[32]={0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};assert(!memcmp(digest,abc,32));
    unsigned counts[]={1,2,3,4,5,chunk-1,chunk,chunk+1,2*chunk,2*chunk+1,1024};
    unsigned id[]={20489,20483,20484};spu_native_job_invocation j={fps[idx],image,size,DESC,descriptor,256,id[idx]};spu_job_abi abi={3,0,0,0,0x3ff10};
    memset(descriptor,0,sizeof descriptor);w32(descriptor+4,IMG);w16(descriptor+8,size/16);w16(descriptor+10,8);w32(descriptor+0x14,256);w32(descriptor+0x18,24576);w16(descriptor+0x1c,512);w16(descriptor+0x1e,2048);w32(descriptor+0x24,weighted?16:8);w32(descriptor+0x30,256);w32(descriptor+0x34,PARAM);w32(descriptor+0x38,64);w32(descriptor+0x3c,CACHE);if(weighted){w32(descriptor+0x40,16384);w32(descriptor+0x44,PAL);}
    unsigned enabled=atoi(argv[3]);if(!enabled){assert(!spu_xrd_native_wanted(j.fingerprint,size));puts("disabled guard passed");return 0;}
    unsigned total=0;for(unsigned t=0;t<64;++t){unsigned n=t<11?counts[t]:1+rnd()%1024;abi.context_tag=t%4;uint32_t dst=t&4?SRC:DST;memset(guest,0xcd,MEM);memset(guest+PARAM,0,256);memset(guest+CACHE,0,64);
        for(unsigned k=0;k<16;++k)w32(guest+PARAM+4*k,finite_word());if(weighted)for(unsigned k=0;k<4096;++k)w32(guest+PAL+4*k,t>=48?rnd():finite_word());w32(guest+PARAM+0x40,SRC);w32(guest+PARAM+0x44,dst);w32(guest+PARAM+0x5c,n);w32(guest+PARAM+0x60,stride*0x10001u);w32(guest+PARAM+0x64,stride*0x10001u);
        for(unsigned i=0;i<n;++i)for(unsigned k=0;k<stride/4;++k)w32(guest+SRC+i*stride+k*4,k<3?finite_word():rnd());
        memcpy(original,guest,MEM);stage(size,abi.context_tag,weighted);ctx.image_id=id[idx];assert(spu_run_with_halt(entries[idx],&ctx)&&ctx.pc==0x3ff00);unsigned rn=ndma;memcpy(reftrace,trace,sizeof trace);memcpy(expected,guest,MEM);
        memcpy(guest,original,MEM);stage(size,abi.context_tag,weighted);ctx.image_id=id[idx];int halted=0;enum spu_native_job_result r=spu_xrd_native_run_staged(&ctx,&j,&abi,&halted);if(r!=SPU_NATIVE_JOB_COMPLETED||!halted||ctx.pc!=0x3ff00||ndma!=rn||memcmp(trace,reftrace,rn*sizeof trace[0])||memcmp(guest,expected,MEM)){fprintf(stderr,"mismatch idx=%u case=%u count=%u result=%d dma=%u/%u\n",idx,t,n,r,ndma,rn);return 1;}total+=n;
    }
    memcpy(guest,original,MEM);stage(size,abi.context_tag,weighted);int halted=77;image[0]^=1;assert(spu_xrd_native_run_staged(&ctx,&j,&abi,&halted)==SPU_NATIVE_JOB_DECLINED&&halted==77&&!ndma);image[0]^=1;
    descriptor[0x4f]=1;stage(size,abi.context_tag,weighted);assert(spu_xrd_native_run_staged(&ctx,&j,&abi,&halted)==SPU_NATIVE_JOB_DECLINED&&!ndma);descriptor[0x4f]=0;
    stage(size,abi.context_tag,weighted);deny=1;assert(spu_xrd_native_run_staged(&ctx,&j,&abi,&halted)==SPU_NATIVE_JOB_DECLINED&&!ndma);deny=0;
    stage(size,abi.context_tag,weighted);w32(ctx.ls+((size+1023)&~1023u)+0x54,1);assert(spu_xrd_native_run_staged(&ctx,&j,&abi,&halted)==SPU_NATIVE_JOB_DECLINED&&!ndma);
    stage(size,abi.context_tag,weighted);w32(ctx.ls+((size+1023)&~1023u)+0x44,PARAM);assert(spu_xrd_native_run_staged(&ctx,&j,&abi,&halted)==SPU_NATIVE_JOB_DECLINED&&!ndma);
    w32(guest+PARAM+0x5c,3);stage(size,abi.context_tag,weighted);fail_at=3;assert(spu_xrd_native_run_staged(&ctx,&j,&abi,&halted)==SPU_NATIVE_JOB_FAILED&&halted&&ndma==3&&ctx.status==SPU_STATUS_STOPPED_BY_HALT);fail_at=0;
    printf("image %u: 64 staged adapter comparisons, %u vertices, 5 clean declines and terminal partial-write failure passed\n",id[idx],total);return 0;
}
