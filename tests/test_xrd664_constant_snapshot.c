#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "../libs/video/rsx_constant_snapshot_cache.h"
int main(void)
{
    static rsx_constant_snapshot_cache ref, split;
    static unsigned char src[RSX_CONSTANT_SNAPSHOT_BYTES], scratch[RSX_CONSTANT_SNAPSHOT_BYTES];
    static unsigned char a[8 * RSX_CONSTANT_SNAPSHOT_BYTES], b[8 * RSX_CONSTANT_SNAPSHOT_BYTES];
    for (unsigned i=0;i<1000;++i) {
        unsigned slot=i%8;
        if (i%3==0) src[(i*79u)%RSX_CONSTANT_BANK_BYTES]^=1;
        if (i%5==0) src[RSX_CONSTANT_BANK_BYTES+(i%256)]^=2;
        if (i%11==0) ref.valid=split.valid=0;
        memcpy(scratch+RSX_CONSTANT_BANK_BYTES,src+RSX_CONSTANT_BANK_BYTES,256);
        if (i%2) memcpy(scratch,src,RSX_CONSTANT_BANK_BYTES);
        unsigned x=rsx_constant_snapshot_record(&ref,src,slot,a);
        unsigned y=rsx_constant_snapshot_record_split(&split,i%2?scratch:src,scratch,slot,b);
        assert(x==y && ref.valid==split.valid && ref.slot==split.slot);
        assert(!memcmp(ref.bytes,split.bytes,sizeof(ref.bytes)));
        assert(!memcmp(a,b,sizeof(a)));
    }
    puts("split constant snapshot: cache and upload bytes match");
    return 0;
}
