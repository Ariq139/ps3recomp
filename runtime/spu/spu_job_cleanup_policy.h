#ifndef PS3RECOMP_SPU_JOB_CLEANUP_POLICY_H
#define PS3RECOMP_SPU_JOB_CLEANUP_POLICY_H
/* Only the unpublished synchronous private-engine job may use this hint.
 * A context that ever entered the holder registry remains listed until
 * unregister. Active/residual bookkeeping forces the authoritative path. */
static inline int spu_job_empty_coh_cleanup(int enabled,int private_engine,
    int private_ls,int listed,unsigned slot,unsigned line,int counted,int reserved)
{
    return enabled&&private_engine&&private_ls&&!listed&&!slot&&!line&&!counted&&!reserved;
}
#endif
