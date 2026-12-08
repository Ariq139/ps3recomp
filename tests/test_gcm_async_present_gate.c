#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../libs/video/gcm_async_present_gate.h"
int main(void){
    for(unsigned s=0;s<8;s++)for(unsigned m=0;m<0x2000;m+=4){
        assert(gcm_async_packet_allowed(s,m,1,1)==(s<7));
        assert(gcm_async_packet_allowed(s,m,2047,0)==(s<7));
        assert(gcm_async_packet_allowed(s,m,2047,1)==(s<7&&m+2046u*4u<=0x1ffc));
    }
    assert(!gcm_async_packet_allowed(7,0x920,1,0));
    assert(!gcm_async_packet_allowed(7,0x924,1,1));
    assert(!gcm_async_packet_allowed(6,0x1ffc,2,1));
    puts("async FIFO packet gate PASS");
}
