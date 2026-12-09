/* Pure topology policy. Logical indices are NOT assumed to describe SMT. */
#ifndef PS3_HOST_BALANCE_POLICY_H
#define PS3_HOST_BALANCE_POLICY_H
#include <stdint.h>
#define PS3_HOST_CPU_MAX 64
typedef struct {
    unsigned logical,core,cache,efficiency;
    unsigned eligible,load; /* load 0..100, aggregate system utilization */
} ps3_host_cpu;
typedef struct {
    unsigned weight,critical,cache;
    uint64_t allowed;
} ps3_host_role;

/* Penalize whole-core occupancy first, logical occupancy second. The
 * efficiency class is ordinal, not a clock-speed ratio. Cache locality is
 * a small tie-breaker; never pack hot threads together to save cache moves. */
static inline unsigned ps3_host_cpu_score(const ps3_host_cpu* a,unsigned n,
    const unsigned* weights,unsigned i,ps3_host_role role,unsigned adaptive)
{
    unsigned core_weight=0,core_load=0,fastest=0;
    for(unsigned j=0;j<n;++j){
        if(a[j].eligible && a[j].logical<64 &&
           (role.allowed&(UINT64_C(1)<<a[j].logical)) && a[j].efficiency>fastest)
            fastest=a[j].efficiency;
        if(a[j].core==a[i].core){
            core_weight+=weights[j];
            if(a[j].load>core_load)core_load=a[j].load;
        }
    }
    unsigned slow=(a[i].efficiency<fastest)?1u:0u;
    unsigned score=core_weight*32u+weights[i]*16u;
    if(role.critical)score+=slow*72u;
    else if(!slow && fastest)score+=8u;
    if(adaptive)score+=core_load*3u+a[i].load;
    if(role.cache!=~0u && role.cache!=a[i].cache)score+=12u;
    return score;
}
static inline int ps3_host_pick_cpu(const ps3_host_cpu* a,unsigned n,const unsigned* weights,
    ps3_host_role role,int current,unsigned adaptive,unsigned threshold)
{
    int best=-1;unsigned score=~0u;
    if(n>PS3_HOST_CPU_MAX)return -1;
    for(unsigned i=0;i<n;++i){
        if(!a[i].eligible || a[i].logical>=64 ||
           !(role.allowed&(UINT64_C(1)<<a[i].logical)))continue;
        unsigned s=ps3_host_cpu_score(a,n,weights,i,role,adaptive);
        if(s<score){best=(int)i;score=s;}
    }
    if(best<0)return -1;
    if(current>=0&&(unsigned)current<n&&a[current].eligible&&a[current].logical<64&&
       (role.allowed&(UINT64_C(1)<<a[current].logical))){
        unsigned old=ps3_host_cpu_score(a,n,weights,(unsigned)current,role,adaptive);
        if(old<=score || old-score<threshold)return current;
    }
    return best;
}
static inline unsigned ps3_host_extra_capacity(unsigned physical,unsigned mandatory,unsigned reserve)
{
    if(mandatory>=physical || reserve>=physical-mandatory)return 0;
    return physical-mandatory-reserve;
}
static inline unsigned ps3_host_adaptive_capacity(unsigned cap,unsigned utilization)
{
    if(utilization>=90)return 0;
    if(utilization>=75)return cap/2;
    return cap;
}
/* CPU time is sampled over a long wall window. Zero active weight for an
 * idle helper; keep a small reservation for a latency-sensitive role.
 * This is neither ready time nor proof of the processor on which it ran. */
static inline unsigned ps3_host_activity_weight(unsigned nominal,unsigned critical,
                                                  unsigned active_percent)
{
    if(active_percent>100)active_percent=100;
    unsigned w=(nominal*active_percent+99u)/100u;
    return w? w : critical?1u:0u;
}
/* Optional helpers may use spare physical cores, not merely idle SMT lanes.
 * critical[] denotes preferred cores of registered critical roles. Hints
 * are not hard reservations; this deliberately errs toward serial work.
 * Do not revoke tokens already held by running helpers. */
static inline unsigned ps3_host_pressure_capacity(const ps3_host_cpu* a,unsigned n,
    const unsigned* critical,unsigned cap,unsigned utilization)
{
    unsigned limit=ps3_host_adaptive_capacity(cap,utilization),spare=0;
    if(n>PS3_HOST_CPU_MAX)return 0;
    for(unsigned i=0;i<n;i++){
        if(!a[i].eligible)continue;
        int first=1,blocked=0;
        for(unsigned j=0;j<n;j++){
            if(a[j].core!=a[i].core)continue;
            if(j<i&&a[j].eligible)first=0;
            if(critical[j]||(a[j].eligible&&a[j].load>=75u))blocked=1;
        }
        if(first&&!blocked)++spare;
    }
    return spare<limit?spare:limit;
}
#endif
