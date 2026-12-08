#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
typedef struct JqImage { uint32_t ea,size,refs,slot; } JqImage;
#include "../libs/spurs/jq_image_directory.h"
int main(void)
{
    JqImage* slots[64]={0};
    JqImage a[5]={0};
    for(unsigned i=0;i<4;++i) {
        a[i].ea=0x1000u+0x4000u*i;a[i].size=1024;a[i].refs=1;
        a[i].slot=jq_directory_choose(slots,8,4,a[i].ea,a[i].size);
        assert(a[i].slot==8+i);
        assert(!jq_directory_publish(slots,&a[i],0));
    }
    for(unsigned i=0;i<4;++i)
        assert(jq_directory_choose(slots,8,4,a[i].ea,a[i].size)==8+i);
    assert(!jq_directory_drop(slots,&a[2],1,0));
    a[4].ea=0x20000;a[4].size=1024;a[4].refs=1;
    a[4].slot=jq_directory_choose(slots,8,4,a[4].ea,a[4].size);
    assert(a[4].slot==10);
    assert(jq_directory_publish(slots,&a[4],0)==&a[2]);
    JqImage b={0x30000,1024,1,8};
    assert(jq_directory_choose(slots,8,4,b.ea,b.size)==8);
    assert(!jq_directory_publish(slots,&b,0));
    assert(jq_directory_drop(slots,&a[0],1,0));
    assert(slots[8]==&b);
    puts("associative JQ image lifetime and collision tests passed");
}
