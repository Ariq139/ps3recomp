/* Standalone writer fixture; never execute guest code. */
#include "spu_job_capture.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint64_t spu_workload_fingerprint(const void* data,size_t n)
{
    const uint8_t*p=data;uint64_t h=1469598103934665603ULL;
    while(n--)h=(h^*p++)*1099511628211ULL;
    return h;
}
static void run(unsigned image,unsigned mode)
{
    spu_context*c=calloc(1,sizeof *c);assert(c);spu_context_init(c,0);
    const uint8_t binary[16]={1,2,3,4};
    const spu_job_abi abi={0,0,0,0,0};
    c->image_id=image;c->gpr[3]._u32[0]=0x3fbc0;c->ls[0x2000]=0x7a;
    SPU_CAP_BEGIN(c,binary,sizeof binary,0x12000,256,0x3fc00,0x3fbc0,2,&abi);
    if(spu_capture_owner==c){
        c->mfc_lsa=0x2000;c->mfc_eal=0x100000;c->mfc_size=16;c->mfc_tag=3;
        SPU_CAP_CHANNEL(c,1,MFC_Cmd,MFC_GET_CMD);
        if(mode!=1)SPU_CAP_TRANSFER(c,MFC_GET_CMD,0x2000,mode==2?0x100010:0x100000,16,c->ls+0x2000);
        SPU_CAP_CMD_DONE(c);
        SPU_CAP_CHANNEL(c,2,MFC_RdTagStat,8);
        /* A later PUT must not change the already captured GET bytes. */
        c->ls[0x2000]=0x5a;c->mfc_eal=0x200000;c->mfc_tag=0;
        SPU_CAP_CHANNEL(c,1,MFC_Cmd,MFC_PUT_CMD);
        SPU_CAP_TRANSFER(c,MFC_PUT_CMD,0x2000,0x200000,16,c->ls+0x2000);
        SPU_CAP_CMD_DONE(c);
        if(mode==3){SPU_CAP_CHANNEL(c,1,MFC_Cmd,MFC_GETLLAR_CMD);SPU_CAP_CMD_DONE(c);}
        if(mode==4)for(unsigned k=0;k<10000;++k)SPU_CAP_CHANNEL(c,3,MFC_RdTagStat,1);
        SPU_CAP_END(c,1,1,0,0,0,0);
        assert(!spu_capture_owner);
    }
    free(c);
}
static void* thread(void*arg)
{ for(unsigned i=0;i<30;++i)run((unsigned)(uintptr_t)arg,0);return NULL; }
int main(int argc,char**argv)
{
    if(argc<2)return 2;
    if(!strcmp(argv[1],"arm")){
        assert(argc==3);remove(argv[2]);for(unsigned i=0;i<65;++i)run(123,0);
        FILE*f=fopen(argv[2],"wb");assert(f);fclose(f);
        for(unsigned i=0;i<130;++i)run(123,0);
    }else if(!strcmp(argv[1],"threads")){
        pthread_t t[8];for(unsigned i=0;i<8;++i)assert(!pthread_create(t+i,NULL,thread,(void*)(uintptr_t)(123+i%2)));
        for(unsigned i=0;i<8;++i)assert(!pthread_join(t[i],NULL));
    }else{
        run(999,0);for(unsigned i=0;i<5;++i)run(123,i);
    }
    return 0;
}
