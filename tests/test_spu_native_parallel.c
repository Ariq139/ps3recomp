#include <assert.h>
#include <stdio.h>
#include "../runtime/spu/spu_native_worker_pool.h"
typedef struct { uint32_t a,b; } input_word;
typedef struct { uint32_t value; int rounding; } output_word;
static void pure_element(const void* src,void* dst)
{
    const input_word* in=(const input_word*)src;
    output_word* out=(output_word*)dst;
    out->value=(in->a*16777619u)^in->b;
    out->rounding=fegetround();
}
int main(void)
{
    static input_word in[4099];
    static output_word serial[4099],parallel[4099];
    for (unsigned i=0;i<4099;++i) { in[i].a=i*53u; in[i].b=i^0xf123u; }
    for (unsigned w=1;w<=5;++w) {
        assert(fesetround(FE_DOWNWARD)==0);
        assert(spu_native_parallel_elements(in,sizeof(*in),serial,sizeof(*serial),4099,1,512,pure_element));
        assert(spu_native_parallel_elements(in,sizeof(*in),parallel,sizeof(*parallel),4099,w,512,pure_element));
        assert(fegetround()==FE_DOWNWARD);
        for (unsigned i=0;i<4099;++i) {
            assert(serial[i].value==parallel[i].value);
            assert(serial[i].rounding==FE_DOWNWARD && parallel[i].rounding==FE_DOWNWARD);
        }
    }
    assert(!spu_native_parallel_elements(in,sizeof(*in),in,sizeof(*serial),4099,4,1,pure_element));
    assert(!spu_native_parallel_elements(in,SIZE_MAX,parallel,sizeof(*parallel),4099,4,1,pure_element));
    assert(spu_native_parallel_elements(NULL,0,NULL,0,0,4,1,pure_element));
    for(unsigned w=1;w<=5;++w) {
        spu_native_pool pool;
        assert(spu_native_pool_init(&pool,w));
        for(unsigned batch=0;batch<128;++batch) {
            const size_t n=batch%3u==0?7u:4099u-batch;
            const int rounding=batch&1u?FE_UPWARD:FE_DOWNWARD;
            assert(fesetround(rounding)==0);
            memset(parallel,0,sizeof parallel);
            assert(spu_native_parallel_elements(in,sizeof(*in),serial,sizeof(*serial),n,1,512,pure_element));
            assert(spu_native_parallel_elements_pool(&pool,in,sizeof(*in),parallel,sizeof(*parallel),n,512,pure_element));
            assert(fegetround()==rounding);
            for(size_t i=0;i<n;++i) {
                assert(serial[i].value==parallel[i].value);
                assert(parallel[i].rounding==rounding);
            }
        }
        assert(!spu_native_parallel_elements_pool(&pool,in,sizeof(*in),in,sizeof(*serial),4099,1,pure_element));
        spu_native_pool_destroy(&pool);
    }
    fesetround(FE_TONEAREST);
    puts("pure parallel elements: serial parity, rounding, and overlap checks");
    return 0;
}
