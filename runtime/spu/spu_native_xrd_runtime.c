#include "spu_native_xrd_runtime.h"
#if defined(PS3RECOMP_XRD_NATIVE_JOBS) && PS3RECOMP_XRD_NATIVE_JOBS
#include "spu_native_xrd_job_plan.h"
#include "spu_native_xrd_identity.h"
#include "../../include/ps3emu/ps3_env_once.h"
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#if defined(PS3RECOMP_XRD_LIVE_JOBS) && PS3RECOMP_XRD_LIVE_JOBS
#include "spu_native_xrd_live_stage.h"
#endif

extern int spu_run_with_halt(spu_lifted_entry_fn,spu_context*);
extern void spu_halt(spu_context*);

typedef struct xrd_scope {
    spu_context* ctx;
    const spu_job_abi* abi;
    const spu_native_job_invocation* job;
    xrd_native_plan plan;
    uint32_t io,cache[2],scratch;
    int rc,halted;
#if defined(PS3RECOMP_XRD_LIVE_JOBS) && PS3RECOMP_XRD_LIVE_JOBS
    xrd_live_job *live;
    uint8_t *vertex;
    xrd_clip_point *points;
#endif
} xrd_scope;
static SPU_THREAD_LOCAL xrd_scope* active;

/* One positively verified raw snapshot per exact fingerprint and thread.
 * All bytes are compared on cache hits; a recycled pointer never suffices. */
static SPU_THREAD_LOCAL struct { int ready; uint8_t bytes[29408]; } verified[3];
static const uint8_t digests[3][32]={
    {0x1a,0xc8,0x93,0x8c,0xab,0xbd,0x1e,0x7e,0xe5,0xb4,0x59,0xf5,0x48,0x60,0xb9,0x05,0x5a,0xcc,0x19,0x7d,0xcc,0xc5,0x18,0x9a,0x9b,0xb1,0x57,0xc8,0x2b,0x1d,0x5b,0x20},
    {0xcb,0xe4,0xed,0x36,0xe5,0x97,0x43,0x0e,0x9e,0xd3,0x3e,0x51,0x68,0x2d,0x1d,0xe0,0x51,0xaf,0x76,0xbf,0x22,0x96,0x3f,0x13,0x9f,0xdc,0xef,0x02,0xf1,0x2b,0x6f,0x3c},
    {0x13,0xdc,0xdc,0xd3,0x77,0xc6,0xf5,0xc2,0x18,0xdb,0x77,0xf9,0xb7,0xd9,0x9d,0xe7,0x6b,0xc6,0xc6,0x04,0x6b,0xbc,0xf5,0x1b,0x05,0x9e,0x41,0x89,0x0a,0xfb,0x67,0x96}
};
static int identity_slot(uint64_t fp,uint32_t size)
{
    if(fp==UINT64_C(0xA96F7BFCEB376D57)&&size==29408)return 0;
    if(fp==UINT64_C(0x6E7DE3E6FC4F280F)&&size==26592)return 1;
    if(fp==UINT64_C(0x3459B0866D6A73E2)&&size==26592)return 2;
    return -1;
}
static int verify_image(const spu_native_job_invocation* j)
{
    int i=identity_slot(j->fingerprint,j->image_size);if(i<0||!j->image)return 0;
    if(verified[i].ready&&!memcmp(verified[i].bytes,j->image,j->image_size))return 1;
    uint8_t digest[32];xrd_sha256(j->image,j->image_size,digest);
    if(memcmp(digest,digests[i],32))return 0;
    memcpy(verified[i].bytes,j->image,j->image_size);verified[i].ready=1;return 1;
}
static int overlap(uint32_t a,uint32_t an,uint32_t b,uint32_t bn)
{ return (uint64_t)a+an>b&&(uint64_t)b+bn>a; }
static int range(void* u,uint32_t ea,uint32_t n,int writing)
{
    xrd_scope*s=u;const uint8_t*d=s->job->descriptor;
    if(!spu_xrd_native_ram(ea,n,writing))return 0;
    if(!writing)return 1;
    if(overlap(ea,n,s->job->job_ea,256)||overlap(ea,n,xrd6_be_word(d+4)&~1u,s->job->image_size)||
       overlap(ea,n,xrd6_be_word(d+0x34),256)||overlap(ea,n,xrd6_be_word(d+0x3c),64))return 0;
    return s->job->image_size!=29408||!overlap(ea,n,xrd6_be_word(d+0x44),16384);
}
static int stage_read(void*u,uint32_t ea,void*dst,uint32_t n)
{
    xrd_scope*s=u;const uint8_t*d=s->job->descriptor;uint32_t lsa;
    if(n==64&&ea==xrd6_be_word(d+0x3c))lsa=s->cache[0];
    else if(n==16384&&s->job->image_size==29408&&ea==xrd6_be_word(d+0x44))lsa=s->cache[1];
    else if(n==256&&ea==xrd6_be_word(d+0x34))lsa=s->io;
    else return -1;
    if(lsa>SPU_LS_SIZE||n>SPU_LS_SIZE-lsa)return -1;
    memcpy(dst,s->ctx->ls+lsa,n);return 0;
}
#if defined(PS3RECOMP_XRD_LIVE_JOBS) && PS3RECOMP_XRD_LIVE_JOBS
static int live_range(void *u,uint32_t ea,uint32_t n,int wr)
{ (void)u;return spu_xrd_native_live_ram(ea,n,wr); }
static int live_dma(void *u,uint32_t cmd,uint32_t lsa,uint32_t ea,uint32_t n,uint32_t tag,uint8_t *bytes)
{
    xrd_scope *s=u;
    if(lsa>=SPU_LS_SIZE||bytes!=s->ctx->ls+lsa)return -1;
    return spu_xrd_native_live_dma(s->ctx,lsa,ea,n,tag,cmd);
}
static int prepare_live(xrd_scope *s,const spu_native_job_invocation *j)
{
    const char *enabled=ps3_env_once("SPU_NATIVE_XRD_LIVE");
    spu_context *c=s->ctx;
    if(!enabled||strcmp(enabled,"1")||s->abi->context_tag||
       c->status!=SPU_STATUS_STOPPED||spu_channel_has_data(&c->ch_out_mbox)||
       spu_channel_has_data(&c->ch_out_intr_mbox)||!spu_xrd_native_live_ready(c))return 0;
    /* The existing raw-image SHA-256 registry gates this branch. Select
     * the canonical implementation by identity, not diagnostic image ID. */
    const unsigned images[]={20489,20483,20484};
    const int slot=identity_slot(j->fingerprint,j->image_size);
    if(slot<0||slot>=3)return 0;
    s->live=malloc(sizeof(*s->live));
    if(!s->live||!xrd_live_prepare_staged(s->live,images[slot],j->image_size,j->job_ea,
                         j->descriptor,c->ls,live_range,NULL))return 0;
    const xrd_live_job *p=s->live;
    const uint32_t scr=xrd_index_be16(j->descriptor+0x1e)*16u;
    if(c->gpr[1]._u32[0]!=p->cache-32||
       c->gpr[1]._u32[1]!=p->cache-32-(p->layout.base+24576+scr))return 0;
    /* Additional read-only validation under the existing JQ payload-lifetime
     * contract. Never discover an unsupported index after publishing a PUT
     * when it can be rejected at preflight. Normal DMA still reads the data. */
    const uint8_t *indices=spu_xrd_native_live_peek(p->layout.isrc,p->indices*2u);
    if(!indices)return 0;
    for(unsigned i=0;i<p->indices;++i)if(xrd_index_be16(indices+2*i)>=p->vertices)return 0;
    if(p->image==20489){
        const uint8_t *src=spu_xrd_native_live_peek(p->layout.vsrc,p->vertices*28u);
        if(!src)return 0;
        for(unsigned i=0;i<p->vertices;++i)for(unsigned k=0;k<4;++k)
            if(src[i*28u+24u+k]>=p->matrices)return 0;
    }
    s->vertex=malloc(p->vertices*p->stride);
    s->points=malloc(p->vertices*sizeof(*s->points));
    return s->vertex&&s->points;
}
#endif
static int prepare(const spu_native_job_invocation*j)
{
    xrd_scope*s=active;if(!s||s->job!=j)return 0;
    spu_context*c=s->ctx;const spu_job_abi*a=s->abi;
    const uint32_t cp=0x3fbc0,dp=0x3fc00;
    if(!a||a->flags!=3||a->context_tag>3||a->manager_interface_ls||a->manager_entry_slot_ls||a->manager_entry_ls!=0x3ff10||
       j->descriptor_size!=256||!c->spurs_job_services||c->policy_mode||c->spu_group_id||c->ls!=c->ls_store||
       c->pc||c->int_enable||c->event_mask||c->resv_valid||c->list_stall_mask||c->stop_request||
       c->gpr[0]._u32[0]!=0x3ff00||c->gpr[3]._u32[0]!=cp||c->gpr[4]._u32[0]!=dp||
       memcmp(c->ls+dp,j->descriptor,256))return 0;
#if defined(PS3RECOMP_XRD_LIVE_JOBS) && PS3RECOMP_XRD_LIVE_JOBS
    if(xrd6_be_word(j->descriptor+0x14)==144)return prepare_live(s,j);
#endif
    const uint8_t*p=c->ls+cp;const int weighted=j->image_size==29408;
    s->io=(j->image_size+1023u)&~1023u;s->scratch=s->io+1024+24576;
    s->cache[0]=s->scratch+32768+8192;s->cache[1]=s->cache[0]+1024;
    if(xrd6_be_word(p)!=s->io||xrd6_be_word(p+4)!=s->cache[0]||
       xrd6_be_word(p+8)!=(weighted?s->cache[1]:0)||xrd6_be_word(p+12)||xrd6_be_word(p+16)||
       xrd6_be_word(p+0x14)!=0x2003fbf0||xrd_be16(p+0x18)!=1||xrd_be16(p+0x1a)!=(weighted?2:1)||
       xrd6_be_word(p+0x1c)!=s->io+1024||xrd6_be_word(p+0x20)!=s->scratch||
       xrd6_be_word(p+0x24)!=a->context_tag||xrd6_be_word(p+0x28)||xrd6_be_word(p+0x2c)!=j->job_ea||
       xrd6_be_word(p+0x34)!=a->manager_entry_ls||s->cache[1]+16384>cp||
       c->gpr[1]._u32[0]!=s->cache[0]-32||c->gpr[1]._u32[1]!=8192-32)return 0;
    return xrd_native_prepare(&s->plan,j,a->context_tag,range,stage_read,s);
}
static int transfer(xrd_scope*s,uint32_t ea,void*dst,const void*src,uint32_t n,uint32_t tag,uint32_t cmd)
{
    /* Keep normal MFC submission, reservation and RSX publication hooks.
     * The scratch buffer is private; no guest code or LS register arithmetic. */
    uint32_t lsa=s->scratch+(ea&15u);
    if(!n||n>8192||n>SPU_LS_SIZE-lsa)return -1;
    if(src)memcpy(s->ctx->ls+lsa,src,n);
    if(spu_xrd_native_dma(s->ctx,lsa,ea,n,tag,cmd))return -1;
    if(dst)memcpy(dst,s->ctx->ls+lsa,n);
    return 0;
}
static int native_read(void*u,uint32_t ea,void*dst,uint32_t n)
{ xrd_scope*s=u;return transfer(s,ea,dst,NULL,n,s->plan.get_tag,MFC_GET_CMD); }
static int native_write(void*u,uint32_t ea,const void*src,uint32_t n)
{ xrd_scope*s=u;return transfer(s,ea,NULL,src,n,s->plan.put_tag,MFC_PUT_CMD); }
static void native_entry(spu_context*c)
{
    xrd_scope*s=active;
    if(!s||s->ctx!=c){c->status=SPU_STATUS_STOPPED_BY_HALT;spu_halt(c);return;}
#if defined(PS3RECOMP_XRD_LIVE_JOBS) && PS3RECOMP_XRD_LIVE_JOBS
    if(s->live){
        xrd_live_run run;
        s->rc=xrd_live_execute(&run,s->live,c->ls+s->live->layout.base,
                              s->vertex,s->points,live_dma,s);
        if(!s->rc)s->rc=spu_xrd_native_live_finish(c);
    }else
#endif
        s->rc=xrd_native_execute(&s->plan,native_read,native_write,s);
    if(s->rc)c->status=SPU_STATUS_STOPPED_BY_HALT;
    else c->pc=0x3ff00;
    spu_halt(c);
}
static int execute(const spu_native_job_invocation*j)
{
    xrd_scope*s=active;if(!s||s->job!=j)return -1;
    s->rc=-1;s->halted=spu_run_with_halt(native_entry,s->ctx);
    if(s->rc||!s->halted||s->ctx->pc!=0x3ff00||s->ctx->status==SPU_STATUS_STOPPED_BY_HALT||s->ctx->status==SPU_STATUS_STOPPED_BY_STOP){
        s->ctx->status=SPU_STATUS_STOPPED_BY_HALT;return -1;
    }
    return 0;
}
static const spu_native_job_replacement entries[]={
    {UINT64_C(0xA96F7BFCEB376D57),29408,"SPU_NATIVE_XRD_20489",1,verify_image,prepare,execute},
    {UINT64_C(0x6E7DE3E6FC4F280F),26592,"SPU_NATIVE_XRD_20483",1,verify_image,prepare,execute},
    {UINT64_C(0x3459B0866D6A73E2),26592,"SPU_NATIVE_XRD_20484",1,verify_image,prepare,execute}
};
#if defined(PS3RECOMP_XRD_OPTIMIZE) && PS3RECOMP_XRD_OPTIMIZE
#define XRD_COMPILED_PROFILE 1
#else
#define XRD_COMPILED_PROFILE 0
#endif
int spu_xrd_native_wanted(uint64_t fp,uint32_t size)
{
    int i=identity_slot(fp,size);if(i<0||active)return 0;
    const char* e=ps3_env_once("SPU_NATIVE_XRD_EXPERIMENTAL");
    return e&&!strcmp(e,"1")&&spu_native_job_enabled(&entries[i],ps3_env_once,XRD_COMPILED_PROFILE);
}
enum spu_native_job_result spu_xrd_native_run_staged(spu_context*c,const spu_native_job_invocation*j,
    const spu_job_abi*a,int*halted)
{
    if(!c||!j||!halted||!spu_xrd_native_wanted(j->fingerprint,j->image_size))return SPU_NATIVE_JOB_DECLINED;
    xrd_scope s;s.ctx=c;s.abi=a;s.job=j;s.halted=0;s.rc=-1;
#if defined(PS3RECOMP_XRD_LIVE_JOBS) && PS3RECOMP_XRD_LIVE_JOBS
    s.live=NULL;s.vertex=NULL;s.points=NULL;
#endif
    active=&s;
    enum spu_native_job_result r=spu_native_job_try(entries,sizeof entries/sizeof entries[0],j,ps3_env_once,XRD_COMPILED_PROFILE);
    active=NULL;
#if defined(PS3RECOMP_XRD_LIVE_JOBS) && PS3RECOMP_XRD_LIVE_JOBS
    free(s.points);free(s.vertex);free(s.live);
#endif
    if(r!=SPU_NATIVE_JOB_DECLINED)*halted=s.halted;
    static atomic_uint counts[3][3];unsigned i=(unsigned)identity_slot(j->fingerprint,j->image_size),k=(unsigned)(r+1);
    unsigned n=atomic_fetch_add_explicit(&counts[i][k],1,memory_order_relaxed)+1;
    if(n<=2||(!(n&4095u)&&ps3_env_once("SPU_NATIVE_XRD_STATS")))
        fprintf(stderr,"[xrd-native] fp=%016llX image=%d %s count=%u\n",(unsigned long long)j->fingerprint,j->image_id,
                r==SPU_NATIVE_JOB_COMPLETED?"completed":r==SPU_NATIVE_JOB_DECLINED?"declined":"failed",n);
    return r;
}
#endif
