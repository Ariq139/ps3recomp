#include <assert.h>
#include <stdio.h>
#include "../libs/video/rsx_raw_layout_guard.h"
int main(void)
{
    assert(rsx_raw_layout_guard(0,7,48,7,48,256));
    assert(!rsx_raw_layout_guard(0,65535,256,65535,256,256));
    assert(rsx_raw_layout_guard(1,65535,256,65535,256,256));
    assert(!rsx_raw_layout_guard(1,65535,256,7,48,256));
    assert(!rsx_raw_layout_guard(1,7,48,3,48,256));
    assert(!rsx_raw_layout_guard(1,7,48,7,64,256));
    assert(!rsx_raw_layout_guard(1,0,0,0,0,256));
    puts("raw full-layout eligibility preserves analyzed layout");
    return 0;
}
