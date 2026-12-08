#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../libs/video/rsx_raw_plan_cache.h"

int main(void)
{
    rsx_raw_plan_cache cache = {0};
    uint32_t key[4] = {1, 2, 3, 4}, plan[4] = {21, 22, 23, 24};
    uint8_t input[6] = {0, 1, 0, 2, 0, 1};
    uint32_t ids[3] = {0, 1, 0}, dense[2] = {1, 2};
    uint32_t got_plan[4] = {0}, got_ids[3] = {0}, got_dense[3] = {0};
#define GET() rsx_raw_plan_cache_lookup(&cache,key,sizeof key,input,sizeof input,got_plan,sizeof got_plan,got_ids,got_dense,3)
#define PUT() rsx_raw_plan_cache_store(&cache,key,sizeof key,input,sizeof input,plan,sizeof plan,ids,dense,3,2,2)
    assert(!GET()); assert(PUT()); assert(GET()==2);
    assert(!memcmp(plan,got_plan,sizeof plan) && !memcmp(ids,got_ids,sizeof ids));
    assert(!memcmp(dense,got_dense,sizeof dense));
    rsx_raw_plan_view view;
    assert(rsx_raw_plan_cache_lookup_view(&cache,key,sizeof key,input,sizeof input,
        got_plan,sizeof got_plan,&view,3)==2);
    assert(((uintptr_t)view.ids & 3u)==0 && ((uintptr_t)view.dense & 3u)==0);
    assert(view.dense_count==2 && !memcmp(view.ids,ids,sizeof ids) &&
        !memcmp(view.dense,dense,sizeof dense));
    input[2]^=1; assert(!GET()); input[2]^=1; assert(GET()==2);
    for (unsigned i=0;i<4;++i) { key[i]^=1; assert(!GET()); key[i]^=1; }
    /* Caller scratch reuse cannot mutate cached IDs, plan or indices. */
    got_plan[0]=0; got_ids[0]=99; got_dense[0]=99;
    assert(GET()==2 && got_plan[0]==21 && got_ids[0]==0 && got_dense[0]==1);
    assert(!rsx_raw_plan_cache_store(&cache,key,SIZE_MAX,input,6,plan,16,ids,dense,3,2,2));
    assert(!rsx_raw_plan_cache_store(&cache,key,16,input,6,plan,16,ids,dense,3,4,2));
    assert(!rsx_raw_plan_cache_store(&cache,key,16,input,6,plan,16,ids,dense,3,2,1));
    /* Eight new entries evict the original, including zero-input arrays. */
    for (unsigned i=0;i<RSX_RAW_PLAN_CACHE_SLOTS;++i) {
        key[0]=100+i;
        assert(rsx_raw_plan_cache_store(&cache,key,16,NULL,0,plan,16,ids,NULL,3,0,1));
        assert(rsx_raw_plan_cache_lookup(&cache,key,16,NULL,0,got_plan,16,got_ids,got_dense,3)==1);
    }
    key[0]=1; assert(!GET());
    rsx_raw_plan_cache_destroy(&cache); assert(!GET());
    puts("raw preparation cache: exact inputs, plan/ID snapshots, modes, bounds and eviction PASS");
    return 0;
}
