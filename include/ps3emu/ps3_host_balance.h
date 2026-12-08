/* Opt-in Windows topology hints and shared optional compute budget.
 * Included by ps3_host_sched.h after Windows and standard headers.
 * No guest task ever waits for a budget token. */
#ifndef PS3_HOST_BALANCE_H
#define PS3_HOST_BALANCE_H
#include "ps3_host_balance_policy.h"
#ifdef _WIN32
#include <pdh.h>
#include <wchar.h>
enum { PS3_BALANCE_SLOTS=128, PS3_BALANCE_OS=0, PS3_BALANCE_STATIC=1, PS3_BALANCE_ADAPTIVE=2 };
typedef struct {
    HANDLE handle;
    ps3_host_role role;
    int cpu;
    ULONGLONG changed,cpu_ticks,sample_ms;
    unsigned active_weight;
} ps3_host_balance_slot;
typedef struct {
    INIT_ONCE once;
    SRWLOCK lock;
    unsigned mode,count,physical,cap,used,load_valid,utilization,pressure_cap;
    int budget_enabled;
    ps3_host_cpu cpu[PS3_HOST_CPU_MAX];
    ps3_host_balance_slot slots[PS3_BALANCE_SLOTS];
} ps3_host_balance_state;
/* Same COMDAT technique as ps3_ftrace.h, one process-wide policy across C
 * and C++ translation units and the self-contained runtime fixtures. */
#ifdef __cplusplus
extern "C" {
#endif
#if defined(_MSC_VER)||defined(__MINGW32__)
__declspec(selectany) ps3_host_balance_state g_ps3_host_balance={0};
#else
__attribute__((weak)) ps3_host_balance_state g_ps3_host_balance={0};
#endif
#ifdef __cplusplus
}
#endif

static inline int ps3_host_thread_cpu_ticks(HANDLE h,ULONGLONG* ticks)
{
    FILETIME create,exit,kernel,user;
    if(!GetThreadTimes(h,&create,&exit,&kernel,&user))return 0;
    *ticks=(((ULONGLONG)kernel.dwHighDateTime<<32)|kernel.dwLowDateTime)
          +(((ULONGLONG)user.dwHighDateTime<<32)|user.dwLowDateTime);
    return 1;
}
static inline void ps3_host_balance_reap(ps3_host_balance_state* s,unsigned* weights)
{
    memset(weights,0,sizeof(unsigned)*PS3_HOST_CPU_MAX);
    for(unsigned i=0;i<PS3_BALANCE_SLOTS;i++){
        ps3_host_balance_slot* t=&s->slots[i];
        if(!t->handle)continue;
        if(WaitForSingleObject(t->handle,0)==WAIT_OBJECT_0){
            CloseHandle(t->handle);memset(t,0,sizeof(*t));continue;
        }
        if(t->cpu>=0&&(unsigned)t->cpu<s->count)weights[t->cpu]+=t->active_weight;
    }
}
static inline int ps3_host_set_ideal(HANDLE h,unsigned cpu)
{
    PROCESSOR_NUMBER p={0};p.Number=(BYTE)cpu;
    return SetThreadIdealProcessorEx(h,&p,NULL)!=0;
}
/* PDH uses documented English counter paths. Optional API loaded at run
 * time; no new import library. Sampling is off the critical threads and
 * no ready-time inference is made from utilization. */
static DWORD WINAPI ps3_host_balance_monitor(LPVOID unused)
{
    (void)unused;
    ps3_host_balance_state* s=&g_ps3_host_balance;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    HMODULE dll=LoadLibraryW(L"pdh.dll");
    if(!dll)return 0;
    typedef PDH_STATUS (WINAPI *open_fn)(LPCWSTR,DWORD_PTR,PDH_HQUERY*);
    typedef PDH_STATUS (WINAPI *add_fn)(PDH_HQUERY,LPCWSTR,DWORD_PTR,PDH_HCOUNTER*);
    typedef PDH_STATUS (WINAPI *collect_fn)(PDH_HQUERY);
    typedef PDH_STATUS (WINAPI *format_fn)(PDH_HCOUNTER,DWORD,LPDWORD,PPDH_FMT_COUNTERVALUE);
    typedef PDH_STATUS (WINAPI *close_fn)(PDH_HQUERY);
    open_fn open=(open_fn)(void*)GetProcAddress(dll,"PdhOpenQueryW");
    add_fn add=(add_fn)(void*)GetProcAddress(dll,"PdhAddEnglishCounterW");
    collect_fn collect=(collect_fn)(void*)GetProcAddress(dll,"PdhCollectQueryData");
    format_fn format=(format_fn)(void*)GetProcAddress(dll,"PdhGetFormattedCounterValue");
    close_fn close=(close_fn)(void*)GetProcAddress(dll,"PdhCloseQuery");
    PDH_HQUERY q=NULL;PDH_HCOUNTER c[PS3_HOST_CPU_MAX]={0};
    if(!open||!add||!collect||!format||!close||open(NULL,0,&q)!=0)goto done;
    for(unsigned i=0;i<s->count;i++){
        wchar_t name[128];
        /* Single processor group only. These counters report logical CPU
         * busy time, not frequency-normalized utility or ready delay. */
        swprintf(name,128,L"\\Processor Information(0,%u)\\%% Processor Time",s->cpu[i].logical);
        if(add(q,name,0,&c[i])!=0)c[i]=NULL;
    }
    if(collect(q)!=0)goto done;
    for(;;){
        Sleep(2000);
        if(collect(q)!=0){
            AcquireSRWLockExclusive(&s->lock);s->load_valid=0;
            ReleaseSRWLockExclusive(&s->lock);continue;
        }
        unsigned load[PS3_HOST_CPU_MAX],valid=0,total=0;
        for(unsigned i=0;i<s->count;i++){
            PDH_FMT_COUNTERVALUE v;
            if(!c[i]||format(c[i],PDH_FMT_LONG,NULL,&v)!=0||v.CStatus>1||v.longValue<0){load[i]=101;continue;}
            load[i]=(unsigned)v.longValue>100?100u:(unsigned)v.longValue;
            if(s->cpu[i].eligible){++valid;total+=load[i];}
        }
        AcquireSRWLockExclusive(&s->lock);
        unsigned eligible=0;
        for(unsigned i=0;i<s->count;i++)eligible+=s->cpu[i].eligible!=0;
        /* Never treat unavailable samples as idle cores. */
        if(!valid||valid!=eligible){s->load_valid=0;ReleaseSRWLockExclusive(&s->lock);continue;}
        s->utilization=total/valid;s->load_valid=1;
        for(unsigned i=0;i<s->count;i++)s->cpu[i].load=load[i]>100?100:load[i];
        unsigned weights[PS3_HOST_CPU_MAX];
        ps3_host_balance_reap(s,weights);
        ULONGLONG now=GetTickCount64();
        memset(weights,0,sizeof(weights));
        unsigned critical[PS3_HOST_CPU_MAX]={0};
        for(unsigned i=0;i<PS3_BALANCE_SLOTS;i++){
            ps3_host_balance_slot* t=&s->slots[i];
            if(!t->handle||t->cpu<0||(unsigned)t->cpu>=s->count)continue;
            ULONGLONG ticks=0;
            if(ps3_host_thread_cpu_ticks(t->handle,&ticks)){
                if(t->sample_ms&&now>t->sample_ms&&ticks>=t->cpu_ticks){
                    double pct=(double)(ticks-t->cpu_ticks)/((double)(now-t->sample_ms)*100.0);
                    unsigned busy=pct>=100.0?100u:(unsigned)pct;
                    t->active_weight=ps3_host_activity_weight(t->role.weight,t->role.critical,busy);
                }
                t->sample_ms=now;t->cpu_ticks=ticks;
            }else t->active_weight=t->role.weight;
            weights[t->cpu]+=t->active_weight;
        }
        /* At most one hint change per sample, at least 6 seconds per role.
         * Ignore the role's own reservation while scoring alternatives. */
        for(unsigned i=0;i<PS3_BALANCE_SLOTS;i++){
            ps3_host_balance_slot* t=&s->slots[i];
            if(!t->handle||t->cpu<0||now-t->changed<6000)continue;
            weights[t->cpu]-=t->active_weight;
            int next=ps3_host_pick_cpu(s->cpu,s->count,weights,t->role,t->cpu,1,100);
            if(next>=0&&next!=t->cpu&&ps3_host_set_ideal(t->handle,s->cpu[next].logical)){
                t->cpu=next;t->role.cache=s->cpu[next].cache;t->changed=now;
                weights[next]+=t->active_weight;
                break;
            }
            weights[t->cpu]+=t->active_weight;
        }
        for(unsigned i=0;i<PS3_BALANCE_SLOTS;i++){
            const ps3_host_balance_slot* t=&s->slots[i];
            if(t->handle&&t->role.critical&&t->cpu>=0&&(unsigned)t->cpu<s->count)
                critical[t->cpu]=1;
        }
        s->pressure_cap=ps3_host_pressure_capacity(s->cpu,s->count,critical,s->cap,s->utilization);
        ReleaseSRWLockExclusive(&s->lock);
    }
done:
    if(q&&close)close(q);
    FreeLibrary(dll);
    fprintf(stderr,"[host-balance] per-CPU counters unavailable; keeping static hints\n");
    return 0;
}
static BOOL CALLBACK ps3_host_balance_init(PINIT_ONCE once,PVOID param,PVOID* context)
{
    (void)once;(void)param;(void)context;
    ps3_host_balance_state* s=&g_ps3_host_balance;
    InitializeSRWLock(&s->lock);
    const char* mode=getenv("PS3_HOST_SCHEDULER");
    if(mode&&!strcmp(mode,"BALANCED"))s->mode=PS3_BALANCE_STATIC;
    else if(mode&&!strcmp(mode,"ADAPTIVE"))s->mode=PS3_BALANCE_ADAPTIVE;
    const char* budget=getenv("PS3_HOST_WORKER_BUDGET");
    uint64_t cap=0;
    int automatic=budget&&!strcmp(budget,"AUTO");
    if(budget&&!strcmp(budget,"0"))s->budget_enabled=1;
    else if(ps3_host_parse_positive(budget,64,&cap))s->budget_enabled=1;
    s->cap=(unsigned)cap;
    DWORD_PTR process=0,system=0;
    typedef BOOL (WINAPI *cpu_sets_fn)(PSYSTEM_CPU_SET_INFORMATION,ULONG,PULONG,HANDLE,ULONG);
    cpu_sets_fn query=NULL;
    ULONG bytes=0,got=0;
    unsigned char* raw=NULL;
    unsigned off=0;
    if(!s->mode&&!automatic)return TRUE;
    if(GetActiveProcessorGroupCount()!=1)goto unavailable;
    if(!GetProcessAffinityMask(GetCurrentProcess(),&process,&system))goto unavailable;
    /* Load dynamically so older Windows builds retain the OS path. */
    query=(cpu_sets_fn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetSystemCpuSetInformation");
    if(!query)goto unavailable;
    query(NULL,0,&bytes,GetCurrentProcess(),0);
    if(!bytes||bytes>1024u*1024u)goto unavailable;
    raw=(unsigned char*)malloc(bytes);
    if(!raw)goto unavailable;
    got=bytes;
    if(!query((PSYSTEM_CPU_SET_INFORMATION)raw,bytes,&got,GetCurrentProcess(),0)||got>bytes){free(raw);goto unavailable;}
    while(off<got){
        PSYSTEM_CPU_SET_INFORMATION v=(PSYSTEM_CPU_SET_INFORMATION)(raw+off);
        if(got-off<8||v->Size<8||v->Size>got-off){s->count=0;break;}
        if(v->Type==CpuSetInformation){
            if(v->Size<sizeof(SYSTEM_CPU_SET_INFORMATION)){s->count=0;break;}
            unsigned p=v->CpuSet.LogicalProcessorIndex;
            if(v->CpuSet.Group==0&&p<sizeof(DWORD_PTR)*8u&&(process&((DWORD_PTR)1<<p))){
                if(s->count==PS3_HOST_CPU_MAX){s->count=0;break;}
                ps3_host_cpu* a=&s->cpu[s->count++];
                a->logical=p;a->core=v->CpuSet.CoreIndex;a->cache=v->CpuSet.LastLevelCacheIndex;
                a->efficiency=v->CpuSet.EfficiencyClass;
                a->eligible=!v->CpuSet.Parked&&(!v->CpuSet.Allocated||v->CpuSet.AllocatedToTargetProcess);
            }
        }
        off+=v->Size;
    }
    free(raw);
    for(unsigned i=0;i<s->count;i++){
        if(!s->cpu[i].eligible)continue;
        int first=1;
        for(unsigned j=0;j<i;j++)if(s->cpu[j].eligible&&s->cpu[j].core==s->cpu[i].core)first=0;
        s->physical+=(unsigned)first;
    }
    if(!s->physical)goto unavailable;
    if(automatic){
        unsigned jq=2;const char* e=getenv("SPURS_JQ_WORKERS");uint64_t n=0;
        if(e&&!strcmp(e,"0"))jq=0;else if(ps3_host_parse_positive(e,64,&n))jq=(unsigned)n;
        s->cap=ps3_host_extra_capacity(s->physical,2u+jq,1u);
        s->budget_enabled=1;
    }
    if(s->mode==PS3_BALANCE_ADAPTIVE){
        HANDLE h=CreateThread(NULL,0,ps3_host_balance_monitor,NULL,0,NULL);
        if(h)CloseHandle(h);else s->mode=PS3_BALANCE_STATIC;
    }
    fprintf(stderr,"[host-balance] mode=%u physical=%u logical=%u optional_budget=%s%u\n",
            s->mode,s->physical,s->count,s->budget_enabled?"":"unlimited/",s->cap);
    return TRUE;
unavailable:
    s->mode=0;s->count=0;
    if(automatic){s->budget_enabled=1;s->cap=0;}
    fprintf(stderr,"[host-balance] topology unavailable; OS placement retained\n");
    return TRUE;
}
static inline void ps3_host_balance_ensure(void)
{
    InitOnceExecuteOnce(&g_ps3_host_balance.once,ps3_host_balance_init,NULL,NULL);
}
static inline void ps3_host_balance_place(const char* name)
{
    ps3_host_balance_state* s=&g_ps3_host_balance;
    ps3_host_balance_ensure();
    if(!s->mode||!s->count)return;
    GROUP_AFFINITY ga;
    if(!GetThreadGroupAffinity(GetCurrentThread(),&ga)||ga.Group!=0||!ga.Mask)return;
    unsigned hot=!strcmp(name,"MAIN")||!strcmp(name,"RSX")||!strcmp(name,"JQ");
    unsigned helper=!strcmp(name,"VERTEX")||!strcmp(name,"SHADER")||!strcmp(name,"PRESENT");
    ps3_host_role role={hot?4u:helper?1u:2u,hot,~0u,(uint64_t)ga.Mask};
    HANDLE h=NULL;
    if(!DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&h,0,FALSE,DUPLICATE_SAME_ACCESS))return;
    AcquireSRWLockExclusive(&s->lock);
    unsigned weights[PS3_HOST_CPU_MAX];ps3_host_balance_reap(s,weights);
    unsigned i=0;while(i<PS3_BALANCE_SLOTS&&s->slots[i].handle)++i;
    int cpu=ps3_host_pick_cpu(s->cpu,s->count,weights,role,-1,s->load_valid,0);
    if(i<PS3_BALANCE_SLOTS&&cpu>=0&&ps3_host_set_ideal(h,s->cpu[cpu].logical)){
        ps3_host_balance_slot* t=&s->slots[i];
        t->handle=h;t->role=role;t->role.cache=s->cpu[cpu].cache;t->cpu=cpu;t->changed=GetTickCount64();
        t->active_weight=role.weight;
        if(ps3_host_thread_cpu_ticks(h,&t->cpu_ticks))t->sample_ms=t->changed;
        /* Topology changed since monitor's last sample. Until feedback
         * refreshes, do not admit extra speculative helpers. */
        if(s->load_valid&&role.critical)s->pressure_cap=0;
        h=NULL;
    }
    ReleaseSRWLockExclusive(&s->lock);
    if(h)CloseHandle(h);
}
/* Try only: caller must be able to execute serially or defer speculative
 * work. Mandatory JQ jobs and persistent SPU/PPU tasks are never gated. */
static inline unsigned ps3_host_budget_limit(unsigned requested)
{
    ps3_host_balance_ensure();
    const ps3_host_balance_state* s=&g_ps3_host_balance;
    return s->budget_enabled&&s->cap<requested?s->cap:requested;
}
static inline unsigned ps3_host_budget_take(unsigned requested)
{
    ps3_host_balance_state* s=&g_ps3_host_balance;
    ps3_host_balance_ensure();
    if(!s->budget_enabled)return requested;
    if(!requested||!TryAcquireSRWLockExclusive(&s->lock))return 0;
    unsigned cap=s->load_valid?s->pressure_cap:s->cap;
    unsigned n=s->used<cap?cap-s->used:0;
    if(n>requested)n=requested;
    s->used+=n;
    ReleaseSRWLockExclusive(&s->lock);
    return n;
}
static inline void ps3_host_budget_release(unsigned count)
{
    ps3_host_balance_state* s=&g_ps3_host_balance;
    if(!count||!s->budget_enabled)return;
    AcquireSRWLockExclusive(&s->lock);
    if(count>s->used)abort();
    s->used-=count;
    ReleaseSRWLockExclusive(&s->lock);
}
#else
static inline void ps3_host_balance_ensure(void){}
static inline void ps3_host_balance_place(const char* role){(void)role;}
static inline unsigned ps3_host_budget_limit(unsigned n){return n;}
static inline unsigned ps3_host_budget_take(unsigned n){return n;}
static inline void ps3_host_budget_release(unsigned n){(void)n;}
#endif
#endif
