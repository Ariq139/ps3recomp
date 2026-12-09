#include "rsx_draw_run.h"
#include <assert.h>
#include <stdio.h>

static void word(uint8_t* p, uint32_t first, uint32_t n)
{
    p[0] = (uint8_t)(n-1u);
    p[1] = (uint8_t)(first>>16);
    p[2] = (uint8_t)(first>>8);
    p[3] = (uint8_t)first;
}

static void check(const uint8_t* src, uint32_t words, uint32_t cap,
                  uint32_t expected, uint32_t first, uint32_t vertices)
{
    uint32_t a=0xdeadbeefu,b=0x12345678u;
    const uint32_t used=rsx_indexed_run_prefix(src,words,cap,&a,&b);
    assert(used==expected);
    if (used) assert(a==first && b==vertices);
    else assert(a==0xdeadbeefu && b==0x12345678u);
}

int main(void)
{
    uint8_t data[2047*4];
    for (unsigned i=0;i<2047;++i) word(data+i*4, i*256,256);
    check(data,1,12288,0,0,0);
    check(data,2,12288,0,0,0);
    check(data,3,12288,3,0,768);
    check(data,4,12288,3,0,768);
    check(data,2047,12288,48,0,12288);
    check(data,2047,767,0,0,0);
    check(data+48*4,2047-48,12288,48,12288,12288);
    word(data,0xffff00u,256);
    word(data+4,0,256);
    check(data,2,12288,0,0,0);
    word(data,0xffffffu,2);
    check(data,2,12288,0,0,0);
    word(data,100,3); word(data+4,103,6); word(data+8,111,3);
    check(data,3,12288,2,100,9);
    check(data,3,8,0,0,0);
    check(NULL,3,12288,0,0,0);

    /* Independent prefix enumeration over randomized packets with gaps,
     * 24-bit boundary cases, partial triangles and arbitrary caps. */
    uint32_t seed=0x5f3a911du;
    for (unsigned run=0;run<20000;++run) {
        seed=seed*1664525u+1013904223u;
        const uint32_t words=1+seed%127u;
        const uint32_t cap=(seed>>8)%12289u;
        const uint32_t base=run%13u==0 ? 0xfffff0u : seed&0xffffu;
        uint32_t offsets[127], counts[127], next=base;
        for (unsigned i=0;i<words;++i) {
            seed=seed*1664525u+1013904223u;
            counts[i]=1+(seed>>16)%256u;
            offsets[i]=next&0xffffffu;
            word(data+i*4,offsets[i],counts[i]);
            next=offsets[i]+counts[i]+((seed&63u)==0 ? 1u : 0u);
        }
        uint32_t best=0, total=0;
        for (unsigned i=2;i<=words;++i) {
            uint64_t end=base;
            int valid=1;
            for (unsigned j=0;j<i;++j) {
                if (offsets[j]!=end) {valid=0;break;}
                end+=counts[j];
                if (end>0x1000000ull || end-base>cap) {valid=0;break;}
            }
            if (valid && (end-base)%3u==0) {best=i;total=(uint32_t)(end-base);}
        }
        check(data,words,cap,best,base,total);
    }
    /* Quad reference never combines a partial per-word list. */
    for(unsigned run=0;run<20000;++run){
        seed=seed*1664525u+1013904223u;
        const uint32_t words=1u+seed%127u,cap=(seed>>8)%12289u;
        uint32_t base=run%13u==0?0xfffff0u:seed&0xffffu;
        uint32_t expected=0,total=0;
        uint64_t next=base;
        int valid=1;
        for(unsigned i=0;i<words;i++){
            seed=seed*1664525u+1013904223u;
            uint32_t n=4u*(1u+(seed>>16)%64u);
            if((seed&31u)==0)--n;
            uint32_t at=(uint32_t)next&0xffffffu;
            word(data+i*4,at,n);
            if(valid&&(!(n&3u))&&next==at&&next+n<=0x1000000ull&&next+n-base<=cap){
                if(i){expected=i+1u;total=(uint32_t)(next+n-base);}
            }else valid=0;
            next+=n;
            if(seed%47u==0){next+=1;valid=0;}
        }
        uint32_t first=0xdeadbeefu,count=0xabcdefu;
        uint32_t used=rsx_indexed_quad_run_prefix(data,words,cap,&first,&count);
        assert(used==expected);
        if(used)assert(first==base&&count==total);
        else assert(first==0xdeadbeefu&&count==0xabcdefu);
    }
    word(data,100,4);word(data+4,104,4);word(data+8,108,3);
    uint32_t first,count;
    assert(rsx_indexed_quad_run_prefix(data,3,12288,&first,&count)==2&&first==100&&count==8);
    word(data,100,3);word(data+4,103,5);
    assert(!rsx_indexed_quad_run_prefix(data,2,12288,&first,&count));
    puts("draw run: 20000 triangle and 20000 complete-quad randomized prefix checks passed");
    return 0;
}
