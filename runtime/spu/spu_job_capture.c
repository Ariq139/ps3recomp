#include "spu_job_capture.h"
#if defined(PS3RECOMP_SPU_NATIVE_CAPTURE) && PS3RECOMP_SPU_NATIVE_CAPTURE
#include "../../include/ps3emu/ps3_env_once.h"
#include <stdatomic.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define cap_mkdir(p) _mkdir(p)
#define cap_pid() _getpid()
#else
#include <sys/stat.h>
#include <unistd.h>
#define cap_mkdir(p) mkdir((p),0700)
#define cap_pid() getpid()
#endif

/* All metadata is little-endian u32; LS and DMA payloads are raw bytes.
 * Never serialize host pointers, padding, or the whole native context. */
enum { H_VERSION,H_HEADER,H_LENGTH,H_FLAGS,H_IMAGE,H_FP_LO,H_FP_HI,H_BIN,
    H_JOB_EA,H_DESC_SIZE,H_DESC_LS,H_CTX_LS,H_WORKER,H_ABI_FLAGS,H_ABI_TAG,
    H_MANAGER_IFACE,H_MANAGER_SLOT,H_MANAGER_ENTRY,H_LS,H_GPR_WORDS,H_ENTRY_PC,
    H_EVENTS,H_COMPLETED,H_HALTED,H_EXIT_PC,H_STATUS,H_STOP,H_MBOX,H_INTR,
    H_PENDING,H_BEGIN_SEQ,H_END_SEQ,H_SPU_ID,H_STALL,H_RESERVATION,H_MBOX_VALID,
    H_MBOX_CMD,H_RESERVED,H_WORDS };
enum { CAP_HEADER=8+4*H_WORDS, CAP_EVENT=40, CAP_IMAGES=8, CAP_PATH=1024,
       CAP_TRUNCATED=1, CAP_NONPLAIN=2, CAP_MISSING=4, CAP_MISMATCH=8,
       CAP_NESTED=16, CAP_OUTSTANDING=32 };
typedef struct cap_slot { unsigned image; atomic_uint seen, attempted; } cap_slot;
static struct {
    unsigned limit,stride,bytes,total,slots;
    cap_slot slot[CAP_IMAGES];
    char dir[CAP_PATH],arm[CAP_PATH];
} cfg;
static atomic_uint configured,armed,arm_polls,serial,budget;
static SPU_THREAD_LOCAL struct {
    uint8_t* data;
    unsigned used,events,flags,pending,id;
    uint32_t cmd,lsa,size,tag;
    uint64_t ea;
} cap;
SPU_THREAD_LOCAL spu_context* spu_capture_owner;

static void put32(uint8_t*p,uint32_t v)
{ p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24); }
static void hdr(unsigned k,uint32_t v) { put32(cap.data+8+4*k,v); }
static int number(const char* s,unsigned def,unsigned lo,unsigned hi,unsigned* out)
{
    if(!s){*out=def;return 1;}
    if(*s<'0'||*s>'9')return 0;
    char* end;errno=0;unsigned long n=strtoul(s,&end,10);
    if(errno||*end||n<lo||n>hi)return 0;
    *out=(unsigned)n;return 1;
}
static int config(void)
{
    unsigned state=atomic_load_explicit(&configured,memory_order_acquire);
    if(state)return state==2;
    if(!atomic_compare_exchange_strong(&configured,&state,1))return 0;
    unsigned mb;
    if(!number(getenv("SPU_NATIVE_CAPTURE_LIMIT"),100,1,500,&cfg.limit)||
       !number(getenv("SPU_NATIVE_CAPTURE_STRIDE"),32,1,1000000,&cfg.stride)||
       !number(getenv("SPU_NATIVE_CAPTURE_MAX_BYTES"),2097152,524288,8388608,&cfg.bytes)||
       !number(getenv("SPU_NATIVE_CAPTURE_TOTAL_MB"),512,8,2048,&mb))goto fail;
    cfg.total=mb*1048576u;
    const char* p=getenv("SPU_NATIVE_CAPTURE_IMAGES");
    if(!p)p="20489,20483";
    while(*p){
        if(cfg.slots==CAP_IMAGES||*p<'0'||*p>'9')goto fail;
        char* end;errno=0;unsigned long id=strtoul(p,&end,10);
        if(errno||id>INT_MAX||(*end&&*end!=','))goto fail;
        for(unsigned i=0;i<cfg.slots;++i)if(cfg.slot[i].image==id)goto fail;
        cfg.slot[cfg.slots++].image=(unsigned)id;
        if(!*end)break;
        p=end+1;if(!*p)goto fail;
    }
    if(!cfg.slots)goto fail;
    const char* arm=getenv("SPU_NATIVE_CAPTURE_ARM_FILE");
    if(arm){if(strlen(arm)>=sizeof cfg.arm)goto fail;strcpy(cfg.arm,arm);}
    const char* root=getenv("SPU_NATIVE_CAPTURE_DIR");
    if(!root)root="spu_replay";
    if(!*root||strlen(root)>CAP_PATH-100)goto fail;
    (void)cap_mkdir(root);
    for(unsigned i=0;i<32;++i){
        int n=snprintf(cfg.dir,sizeof cfg.dir,"%s/run-%lld-%lu-%u",root,
            (long long)time(NULL),(unsigned long)cap_pid(),i);
        if(n<0||(size_t)n>=sizeof cfg.dir)goto fail;
        if(cap_mkdir(cfg.dir)==0){
            atomic_store(&armed,!cfg.arm[0]);
            fprintf(stderr,"[spu-capture] %s (limit=%u/image stride=%u max=%u bytes/job total=%u MiB)\n",
                cfg.dir,cfg.limit,cfg.stride,cfg.bytes,mb);
            atomic_store_explicit(&configured,2,memory_order_release);return 1;
        }
        if(errno!=EEXIST)break;
    }
fail:
    fprintf(stderr,"[spu-capture] invalid settings or cannot create session directory; capture disabled\n");
    atomic_store_explicit(&configured,3,memory_order_release);return 0;
}
int spu_job_capture_requested(void)
{
    const char* e=ps3_env_once("SPU_NATIVE_CAPTURE");
    return e&&!strcmp(e,"1");
}
static int claim(atomic_uint* v,unsigned n,unsigned max)
{
    unsigned old=atomic_load_explicit(v,memory_order_relaxed);
    while(old<=max&&n<=max-old){
        if(atomic_compare_exchange_weak_explicit(v,&old,old+n,
            memory_order_relaxed,memory_order_relaxed))return 1;
    }
    return 0;
}
static int is_armed(void)
{
    if(atomic_load_explicit(&armed,memory_order_acquire))return 1;
    if(atomic_fetch_add_explicit(&arm_polls,1,memory_order_relaxed)%64)return 0;
    FILE*f=fopen(cfg.arm,"rb");if(!f)return 0;fclose(f);
    if(!atomic_exchange_explicit(&armed,1,memory_order_release))
        fprintf(stderr,"[spu-capture] armed\n");
    return 1;
}
static void event(uint32_t kind,uint32_t pc,uint32_t code,uint32_t value,
    uint32_t lsa,uint64_t ea,uint32_t n,uint32_t tag,const uint8_t* payload)
{
    const unsigned len=payload?n:0;
    if(cap.flags&CAP_TRUNCATED)return;
    if(cap.used>cfg.bytes||CAP_EVENT>cfg.bytes-cap.used||len>cfg.bytes-cap.used-CAP_EVENT){
        cap.flags|=CAP_TRUNCATED;return;
    }
    uint32_t fields[10]={kind,pc,code,value,lsa,(uint32_t)ea,(uint32_t)(ea>>32),n,tag,len};
    for(unsigned i=0;i<10;++i)put32(cap.data+cap.used+4*i,fields[i]);
    cap.used+=CAP_EVENT;
    if(len){memcpy(cap.data+cap.used,payload,len);cap.used+=len;}
    ++cap.events;
}
void spu_job_capture_begin(spu_context*c,const uint8_t*image,uint32_t bytes,uint32_t job_ea,
    uint32_t desc_size,uint32_t desc_ls,uint32_t ctx_ls,unsigned worker,const spu_job_abi*abi)
{
    if(spu_capture_owner){cap.flags|=CAP_NESTED;return;}
    if(!spu_job_capture_requested()||!c||!image||!abi||!bytes||bytes>SPU_LS_SIZE||
       c->ls!=c->ls_store||!desc_size||desc_size>1024||desc_ls>SPU_LS_SIZE-desc_size||
       ctx_ls>SPU_LS_SIZE-48||!config())return;
    cap_slot*s=NULL;
    for(unsigned i=0;i<cfg.slots;++i)if(cfg.slot[i].image==(unsigned)c->image_id){s=&cfg.slot[i];break;}
    if(!s||atomic_load_explicit(&s->attempted,memory_order_relaxed)>=cfg.limit||!is_armed())return;
    if(atomic_fetch_add_explicit(&s->seen,1,memory_order_relaxed)%cfg.stride||
       !claim(&s->attempted,1,cfg.limit))return;
    if(!claim(&budget,cfg.bytes,cfg.total))return;
    uint8_t*data=(uint8_t*)malloc(cfg.bytes);
    if(!data){atomic_fetch_sub(&budget,cfg.bytes);return;}
    memset(&cap,0,sizeof cap);cap.data=data;
    cap.id=atomic_fetch_add_explicit(&serial,1,memory_order_relaxed)+1;
    memset(data,0,CAP_HEADER);memcpy(data,"SPURCAP1",8);
    const uint64_t fp=spu_workload_fingerprint(image,bytes);
    hdr(H_VERSION,1);hdr(H_HEADER,CAP_HEADER);hdr(H_IMAGE,(uint32_t)c->image_id);
    hdr(H_FP_LO,(uint32_t)fp);hdr(H_FP_HI,(uint32_t)(fp>>32));hdr(H_BIN,bytes);
    hdr(H_JOB_EA,job_ea);hdr(H_DESC_SIZE,desc_size);hdr(H_DESC_LS,desc_ls);hdr(H_CTX_LS,ctx_ls);
    hdr(H_WORKER,worker);hdr(H_ABI_FLAGS,abi->flags);hdr(H_ABI_TAG,abi->context_tag);
    hdr(H_MANAGER_IFACE,abi->manager_interface_ls);hdr(H_MANAGER_SLOT,abi->manager_entry_slot_ls);
    hdr(H_MANAGER_ENTRY,abi->manager_entry_ls);hdr(H_LS,SPU_LS_SIZE);hdr(H_GPR_WORDS,512);
    hdr(H_ENTRY_PC,c->pc);hdr(H_BEGIN_SEQ,cap.id);hdr(H_SPU_ID,c->spu_id);
    cap.used=CAP_HEADER;
    for(unsigned r=0;r<128;++r)for(unsigned k=0;k<4;++k){
        put32(data+cap.used,c->gpr[r]._u32[k]);cap.used+=4;
    }
    memcpy(data+cap.used,c->ls,SPU_LS_SIZE);cap.used+=SPU_LS_SIZE;
    spu_capture_owner=c;
}
void spu_job_capture_channel(spu_context*c,uint32_t kind,uint32_t ch,uint32_t v)
{
    if(spu_capture_owner!=c)return;
    if(kind==1&&ch==MFC_Cmd){
        if(cap.pending)cap.flags|=CAP_MISSING;
        cap.cmd=v;cap.lsa=c->mfc_lsa&SPU_LS_MASK;
        cap.ea=((uint64_t)c->mfc_eah<<32)|c->mfc_eal;
        cap.size=c->mfc_size;cap.tag=c->mfc_tag&31u;
        cap.pending=(v==MFC_GET_CMD||v==MFC_PUT_CMD);
        if(!cap.pending)cap.flags|=CAP_NONPLAIN;
        event(kind,c->pc,ch,v,cap.lsa,cap.ea,cap.size,cap.tag,NULL);
    }else event(kind,c->pc,ch,v,0,0,0,0,NULL);
}
void spu_job_capture_transfer(spu_context*c,uint32_t cmd,uint32_t lsa,uint64_t ea,
    uint32_t n,const uint8_t*p)
{
    if(spu_capture_owner!=c)return;
    uint32_t tag=c->mfc_tag&31u;
    if(!cap.pending||cap.cmd!=cmd||cap.lsa!=lsa||cap.ea!=ea||cap.size!=n||cap.tag!=tag)
        cap.flags|=CAP_MISMATCH;
    cap.pending=0;
    if(!p||!n||n>16384||lsa>=SPU_LS_SIZE||n>SPU_LS_SIZE-lsa){cap.flags|=CAP_MISMATCH;return;}
    event(4,c->pc,cmd,0,lsa,ea,n,tag,p);
}
void spu_job_capture_cmd_done(spu_context*c)
{
    if(spu_capture_owner!=c)return;
    if(cap.pending){cap.flags|=CAP_MISSING;cap.pending=0;}
}
void spu_job_capture_end(spu_context*c,int completed,int halted,uint32_t mbox,uint32_t intr,
    int valid,uint32_t command)
{
    if(spu_capture_owner!=c)return;
    spu_capture_owner=NULL;
    if(cap.pending||c->list_stall_mask||c->resv_valid)cap.flags|=CAP_OUTSTANDING;
    hdr(H_LENGTH,cap.used);hdr(H_FLAGS,cap.flags);hdr(H_EVENTS,cap.events);
    hdr(H_COMPLETED,completed!=0);hdr(H_HALTED,halted!=0);hdr(H_EXIT_PC,c->pc&SPU_LS_MASK);
    hdr(H_STATUS,c->status);hdr(H_STOP,c->stop_code);hdr(H_MBOX,mbox);hdr(H_INTR,intr);
    hdr(H_PENDING,cap.pending);hdr(H_END_SEQ,atomic_fetch_add_explicit(&serial,1,memory_order_relaxed)+1);
    hdr(H_STALL,c->list_stall_mask);hdr(H_RESERVATION,c->resv_valid!=0);
    hdr(H_MBOX_VALID,valid!=0);hdr(H_MBOX_CMD,command);
    char path[CAP_PATH+80],temp[CAP_PATH+88];
    snprintf(path,sizeof path,"%s/job-%05u-%08u.spcap",cfg.dir,(unsigned)c->image_id,cap.id);
    snprintf(temp,sizeof temp,"%s.tmp",path);
    FILE*f=fopen(temp,"wb");int ok=0;
    if(f){ok=fwrite(cap.data,1,cap.used,f)==cap.used;if(fclose(f))ok=0;
        if(ok&&rename(temp,path))ok=0;}
    if(!ok){remove(temp);fprintf(stderr,"[spu-capture] failed writing %s\n",path);}
    atomic_fetch_sub_explicit(&budget,cfg.bytes-(ok?cap.used:0),memory_order_relaxed);
    free(cap.data);memset(&cap,0,sizeof cap);
}
#endif
