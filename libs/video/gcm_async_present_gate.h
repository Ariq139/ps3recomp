/* Pure conservative FIFO lookahead gate while a host present is in flight.
 * Never split a method packet: a driver command may have guest effects. */
#ifndef GCM_ASYNC_PRESENT_GATE_H
#define GCM_ASYNC_PRESENT_GATE_H
#include <stdint.h>
static inline int gcm_async_packet_allowed(uint32_t subch,uint32_t method,
                                            uint32_t count,int incrementing)
{
    /* Subchannel 7 includes E920/E924 flip and EB00/EB04 user methods.
     * Incrementing packets crossing subchannel boundaries are uncertain. */
    if(subch>=7u||method>=0x2000u)return 0;
    if(incrementing&&count&&count-1u>(0x1ffcu-method)/4u)return 0;
    return 1;
}
#endif
