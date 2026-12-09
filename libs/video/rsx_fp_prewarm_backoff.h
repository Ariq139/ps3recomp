/* Owner-thread-only policy. Back off speculative work, never demanded work.
 * A demand bytecode miss or a productive prepass resets the delay. */
#ifndef RSX_FP_PREWARM_BACKOFF_H
#define RSX_FP_PREWARM_BACKOFF_H
#define RSX_FP_PREWARM_MAX_SKIP 32u
typedef struct { unsigned delay, remaining; } rsx_fp_prewarm_backoff;
static inline void rsx_fp_prewarm_reset(rsx_fp_prewarm_backoff* b)
{
    b->delay=b->remaining=0;
}
static inline int rsx_fp_prewarm_skip(rsx_fp_prewarm_backoff* b)
{
    if(!b->remaining)return 0;
    --b->remaining;
    return 1;
}
static inline void rsx_fp_prewarm_observe(rsx_fp_prewarm_backoff* b,unsigned captured)
{
    if(captured){rsx_fp_prewarm_reset(b);return;}
    if(!b->delay)b->delay=1;
    else if(b->delay<RSX_FP_PREWARM_MAX_SKIP)b->delay*=2;
    b->remaining=b->delay;
}
#endif
