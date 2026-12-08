/* Host dispatch policy only. Legacy/grouped explicit flags override the
 * opt-in dependency policy. Called by the existing launch-time flag caches
 * under the pool lock. */
#ifndef PS3RECOMP_JQ_SCHEDULER_POLICY_H
#define PS3RECOMP_JQ_SCHEDULER_POLICY_H
#include "../../include/ps3emu/ps3_opt_env.h"
static inline int jq_scheduler_option(const char* name)
{
    const char* e=ps3_opt_env(name);
    if(e)return !strcmp(e,"1");
    e=getenv("SPURS_JQ_SCHEDULER");
    return e&&!strcmp(e,"DEPENDENCY");
}
#endif
