#include <assert.h>
#include <stdio.h>
#define SYS_MEMORY_ALLOC_MAX 1024
#include "../runtime/syscalls/sys_memory_active_index.h"
int main(void)
{
    sys_mem_active_index idx={0};
    unsigned char ref[SYS_MEMORY_ALLOC_MAX]={0};
    uint32_t rnd=0x1245abcd;
    for (unsigned i=0;i<100000;++i) {
        rnd^=rnd<<13; rnd^=rnd>>17; rnd^=rnd<<5;
        unsigned slot=rnd%SYS_MEMORY_ALLOC_MAX;
        ref[slot]=(unsigned char)((rnd>>16)&1);
        sys_mem_index_set(&idx,slot,ref[slot]);
        for (unsigned active=0;active<2;++active) {
            unsigned start=(rnd>>8)%(SYS_MEMORY_ALLOC_MAX+1);
            unsigned j=start;
            while(j<SYS_MEMORY_ALLOC_MAX && ref[j]!=active) ++j;
            assert(sys_mem_index_next(&idx,start,(int)active)==(int)j);
        }
    }
    puts("allocation index preserves slot search");
    return 0;
}
