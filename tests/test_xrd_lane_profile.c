#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../include/ps3emu/ps3_opt_env.h"
static const char *master,*name_override,*value_override,*image_group;
static const char* lookup(const char* name)
{
    if(name_override&&!strcmp(name,name_override))return value_override;
    if(!strcmp(name,"PS3RECOMP_XRD_OPTIMIZE"))return master;
    if(!strcmp(name,"SPURS_JQ_IMAGE_CACHE"))return image_group;
    return NULL;
}
static void expect(const char* name,const char* value)
{
    const char* result=ps3_opt_resolve(name,lookup);
    assert(value?result&&!strcmp(result,value):!result);
}
int main(void)
{
#if defined(PS3RECOMP_XRD_OPTIMIZE) && PS3RECOMP_XRD_OPTIMIZE
    const char* baseline="1";
#else
    const char* baseline=NULL;
#endif
    for(size_t i=0;i<sizeof(ps3_opt_xrd_lane)/sizeof(ps3_opt_xrd_lane[0]);++i){
        const char* name=ps3_opt_xrd_lane[i];
        expect(name,baseline);
        master="1";expect(name,"1");master="0";expect(name,"0");
        master="invalid";expect(name,NULL);master="";expect(name,NULL);
        master="1";name_override=name;value_override="0";expect(name,"0");
        value_override="";expect(name,"");value_override="custom";expect(name,"custom");
        master=NULL;name_override=NULL;value_override=NULL;
    }
    master="1";image_group="0";expect("SPURS_JQ_SHARE_IMAGES","0");
    image_group="bad";expect("SPURS_JQ_SHARE_IMAGES",NULL);
    image_group="1";master="0";expect("SPURS_JQ_SHARE_IMAGES","1");
    name_override="SPURS_JQ_SHARE_IMAGES";value_override="0";expect(name_override,"0");
    name_override=NULL;image_group=NULL;master="1";
    const char* independent[]={"SPU_JOB_PLAN_CACHE","SPU_JOB_COALESCE_DMA","SPU_JOBPROF","SPU_JOBCPU_PER_IMAGE","SPU_DMA_POLL_TRACE","PS3_FTRACE","SPU_PCSAMPLE","SPURS_JQ_WORKERS","SPURS_JQ_SCHEDULER","SPURS_JQ_READY_WAKE","RSX_D3D12_ASYNC_PRESENT","RSX_D3D12_EMPTY_RETIRE_SKIP","RSX_D3D12_FP_PERSISTENT_POOL","SPURS_JQ_SHARED_FINGERPRINT"};
    for(size_t i=0;i<sizeof(independent)/sizeof(independent[0]);i++)expect(independent[i],NULL);
    puts("PASS: XRD lane precedence, defaults and diagnostic isolation");return 0;
}
