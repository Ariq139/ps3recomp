/* Host-only scheduling experiments and optional CPU accounting.
 * No guest priority or affinity state is changed. No clock reads in the
 * disabled hot paths. Failure to configure a thread leaves OS policy intact. */
#ifndef PS3EMU_HOST_SCHED_H
#define PS3EMU_HOST_SCHED_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

/* Strict decimal/hexadecimal, no sign, whitespace, overflow or zero.
 * max is the representable value on this host. */
static inline int ps3_host_parse_positive(const char* s,uint64_t max,uint64_t* out)
{
    if(!s||!*s||!out)return 0;
    unsigned base=10;
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){base=16;s+=2;}
    if(!*s)return 0;
    uint64_t n=0;
    for(;*s;++s){
        unsigned d;
        if(*s>='0'&&*s<='9')d=(unsigned)(*s-'0');
        else if(*s>='a'&&*s<='f')d=(unsigned)(*s-'a')+10u;
        else if(*s>='A'&&*s<='F')d=(unsigned)(*s-'A')+10u;
        else return 0;
        if(d>=base||d>max||n>(max-d)/base)return 0;
        n=n*base+d;
    }
    if(!n)return 0;
    *out=n;
    return 1;
}
static inline unsigned ps3_host_sample_every(const char* name)
{
    uint64_t n=0;
    return ps3_host_parse_positive(getenv(name),1000000u,&n)?(unsigned)n:0;
}
static inline double ps3_host_cpu_seconds(void)
{
#ifdef _WIN32
    FILETIME create,exit,kernel,user;
    if(!GetThreadTimes(GetCurrentThread(),&create,&exit,&kernel,&user))return -1.0;
    uint64_t k=((uint64_t)kernel.dwHighDateTime<<32)|kernel.dwLowDateTime;
    uint64_t u=((uint64_t)user.dwHighDateTime<<32)|user.dwLowDateTime;
    return ((double)k+(double)u)*1e-7;
#elif defined(CLOCK_THREAD_CPUTIME_ID)
    struct timespec t;
    if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t)==0)
        return (double)t.tv_sec+(double)t.tv_nsec*1e-9;
    return -1.0;
#else
    return -1.0;
#endif
}
static inline double ps3_host_wall_seconds(void)
{
#ifdef _WIN32
    LARGE_INTEGER freq,now;
    if(QueryPerformanceFrequency(&freq)&&freq.QuadPart>0&&QueryPerformanceCounter(&now))
        return (double)now.QuadPart/(double)freq.QuadPart;
#else
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t)==0)
        return (double)t.tv_sec+(double)t.tv_nsec*1e-9;
#endif
    return -1.0;
}
/* Role-specific settings, optional numbered worker override. Explicit empty
 * strings suppress inherited role defaults. Read only at host-thread entry. */
static inline const char* ps3_host_role_env(const char* role,int index,const char* suffix)
{
    char name[80];
    if(index>=0){
        snprintf(name,sizeof(name),"PS3_HOST_%s%d_%s",role,index,suffix);
        const char* e=getenv(name);
        if(e)return e;
    }
    snprintf(name,sizeof(name),"PS3_HOST_%s_%s",role,suffix);
    return getenv(name);
}
#include "ps3_host_balance.h"

static inline void ps3_host_sched_apply(const char* role,int index)
{
#ifdef _WIN32
    const char* mask=ps3_host_role_env(role,index,"MASK");
    const char* priority=ps3_host_role_env(role,index,"PRIORITY");
    /* Explicit MASK, including empty, overrides all automatic hints. */
    if(!mask)ps3_host_balance_place(role);
    if(mask&&*mask){
        uint64_t n;
        DWORD_PTR process=0,system=0;
        /* No automatic topology guesses. Processor-group masks are ambiguous
         * on multi-group machines; never set a process-wide affinity mask. */
        if(!ps3_host_parse_positive(mask,(uint64_t)(DWORD_PTR)~(DWORD_PTR)0,&n)||
           GetActiveProcessorGroupCount()!=1||
           !GetProcessAffinityMask(GetCurrentProcess(),&process,&system)||
           ((DWORD_PTR)n&process)!=(DWORD_PTR)n){
            fprintf(stderr,"[host-sched] %s%d affinity rejected: invalid mask, process restriction or multiple groups\n",role,index);
        }else if(!SetThreadAffinityMask(GetCurrentThread(),(DWORD_PTR)n)){
            fprintf(stderr,"[host-sched] %s%d affinity failed error=%lu\n",role,index,(unsigned long)GetLastError());
        }else{
            fprintf(stderr,"[host-sched] %s%d mask=0x%llX\n",role,index,(unsigned long long)n);
        }
    }
    if(priority&&*priority){
        if(strcmp(priority,"above")){
            fprintf(stderr,"[host-sched] %s%d priority rejected (only above is supported)\n",role,index);
        }else{
            int old=GetThreadPriority(GetCurrentThread());
            if(old==THREAD_PRIORITY_ERROR_RETURN||
               (old<THREAD_PRIORITY_ABOVE_NORMAL&&!SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL)))
                fprintf(stderr,"[host-sched] %s%d priority failed error=%lu\n",role,index,(unsigned long)GetLastError());
            else
                fprintf(stderr,"[host-sched] %s%d priority=%d\n",role,index,
                        old>THREAD_PRIORITY_ABOVE_NORMAL?old:THREAD_PRIORITY_ABOVE_NORMAL);
        }
    }
#else
    (void)role;(void)index;
#endif
}

/* Long per-worker windows avoid treating quantized sub-ms Windows thread
 * accounting as precise per-job CPU duration. Off-CPU is NOT ready delay:
 * it includes idle time, waits, blocking and preemption. */
typedef struct {
    double wall,cpu;
    unsigned every,count;
} ps3_host_cpu_window;
static inline void ps3_host_cpu_window_init(ps3_host_cpu_window* w,unsigned every)
{
    w->every=every;w->count=0;w->wall=w->cpu=-1.0;
    if(every){w->wall=ps3_host_wall_seconds();w->cpu=ps3_host_cpu_seconds();}
}
static inline void ps3_host_cpu_window_report(ps3_host_cpu_window* w,const char* role,int index)
{
    double cpu=ps3_host_cpu_seconds(),wall=ps3_host_wall_seconds();
    if(w->count&&w->wall>=0&&w->cpu>=0&&wall>w->wall&&cpu>=w->cpu)
        fprintf(stderr,"[host-cpu] role=%s worker=%d jobs=%u wall=%.3fms cpu=%.3fms\n",
                role,index,w->count,(wall-w->wall)*1e3,(cpu-w->cpu)*1e3);
    w->count=0;w->wall=wall;w->cpu=cpu;
}
static inline void ps3_host_cpu_window_job(ps3_host_cpu_window* w,const char* role,int index)
{
    if(w->every&&++w->count>=w->every)ps3_host_cpu_window_report(w,role,index);
}
#endif
