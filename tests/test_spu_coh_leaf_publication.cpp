/* Compare the authoritative leaf and original hierarchy scans used by PUT.
 * Exhaustive patterns model stable snapshots; the threaded case uses only
 * monotonic production publication and release/acquire synchronization. */
#include "../runtime/spu/spu_coh_bitmap.h"
#include <atomic>
#include <barrier>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <thread>

static unsigned char bitmap[1u << (32 - SPU_COH_LINE_SHIFT - 3)];
static unsigned char other[sizeof bitmap];
static spu_coh_summary summary = {bitmap, {0}, {0}};
static unsigned long long checks,leaf_checks;
static uint32_t rng=0x7317b094u;
static uint32_t next(){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void publish(const unsigned char* bits,const spu_coh_summary* s){
    __atomic_store_n(&g_spu_coh_summary,s,__ATOMIC_RELEASE);
    __atomic_store_n(&g_spu_coh_bits,bits,__ATOMIC_RELEASE);
}
static void mark(uint32_t a){spu_coh_bitmap_mark_indexed(bitmap,&summary,a>>SPU_COH_LINE_SHIFT);}
static uint32_t oracle(const unsigned char* bits,uint32_t first,uint32_t last){
    if(!bits||first>last)return UINT32_MAX;
    uint32_t line=first>>7,end=last>>7;
    for(;;){
        if((__atomic_load_n(&bits[line>>3],__ATOMIC_ACQUIRE)>>(line&7u))&1u)return line<<7;
        if(line==end)return UINT32_MAX;
        ++line;
    }
}
static void check(const unsigned char* bits,uint32_t first,uint32_t last){
    const uint32_t want=oracle(bits,first,last);
    assert(spu_coh_next_reserved(first,last)==want);++checks;
    if(first<=last&&(first>>7)==(last>>7)){
        assert(spu_coh_line_reserved(first)==(want!=UINT32_MAX));++leaf_checks;
    }
}
static void patterns(uint32_t base){
    const uint32_t b=base>>10;
    /* Set summary membership for both bytes before generating snapshots.
     * A summary with extra marks is conservative and valid for the scan. */
    mark(base);mark(base+1024u);
    for(unsigned pattern=0;pattern<65536u;++pattern){
        __atomic_store_n(&bitmap[b],(unsigned char)pattern,__ATOMIC_RELEASE);
        __atomic_store_n(&bitmap[b+1],(unsigned char)(pattern>>8),__ATOMIC_RELEASE);
        for(unsigned lo=0;lo<16;++lo)for(unsigned hi=lo;hi<16;++hi)
            check(bitmap,base+lo*128u+17u,base+hi*128u+23u);
    }
}
static void threaded_publication(){
    /* New bitmap lifetime: reset only while no worker is active. */
    publish(nullptr,nullptr);
    std::memset(bitmap,0,sizeof bitmap);
    std::memset(&summary.groups,0,sizeof summary.groups);
    std::memset(&summary.subgroups,0,sizeof summary.subgroups);
    publish(bitmap,&summary);
    constexpr unsigned rounds=4096;
    std::barrier gate(2);
    std::atomic<unsigned> stage{0};
    auto boundary=[](unsigned i){
        const uint32_t offsets[]={1024u,8192u,65536u};
        return 0x10000000u+i*65536u+offsets[i%3];
    };
    std::thread writer([&]{
        for(unsigned i=0;i<rounds;++i){
            const uint32_t b=boundary(i);
            gate.arrive_and_wait();
            mark(b);stage.store(1,std::memory_order_release);
            gate.arrive_and_wait();
            mark(b-128u);stage.store(2,std::memory_order_release);
            gate.arrive_and_wait();
        }
    });
    for(unsigned i=0;i<rounds;++i){
        const uint32_t b=boundary(i),lo=b-111u,hi=b+100u;
        assert(spu_coh_next_reserved(lo,hi)==UINT32_MAX);
        assert(!spu_coh_line_reserved(lo)&&!spu_coh_line_reserved(hi));
        gate.arrive_and_wait();
        while(stage.load(std::memory_order_acquire)<1){
            const uint32_t r=spu_coh_next_reserved(lo,hi);
            assert(r==UINT32_MAX||r==b);
        }
        assert(spu_coh_next_reserved(lo,hi)==b);
        assert(!spu_coh_line_reserved(lo)&&spu_coh_line_reserved(hi));
        gate.arrive_and_wait();
        while(stage.load(std::memory_order_acquire)<2){
            const uint32_t r=spu_coh_next_reserved(lo,hi);
            assert(r==b||r==b-128u);
        }
        assert(spu_coh_next_reserved(lo,hi)==b-128u);
        assert(spu_coh_next_reserved(b,hi)==b);
        assert(spu_coh_line_reserved(lo)&&spu_coh_line_reserved(hi));
        stage.store(0,std::memory_order_relaxed);
        gate.arrive_and_wait();
    }
    writer.join();
    std::printf("PASS: %u synchronized two-mark publications across leaf/subgroup/group boundaries\n",rounds);
}
int main(){
    publish(nullptr,nullptr);
    check(nullptr,0,UINT32_MAX);check(nullptr,UINT32_MAX,0);
    publish(bitmap,nullptr);
    patterns(0x10000u); // flat
    publish(bitmap,&summary);
    patterns(0x1fc00u); // crosses a coarse-group boundary
    patterns(0x21c00u); // crosses a subgroup boundary
    patterns(0xfffff800u); // final two leaves, including the final guest line
    check(bitmap,UINT32_MAX,UINT32_MAX);check(bitmap,UINT32_MAX,0);
    /* Unrelated bitmap publisher must not be filtered by this summary. */
    other[1]=0x80;publish(other,&summary);
    check(other,0,2047u);check(other,1921u,1927u);check(other,1921u,8192u);
    /* Test short and long scans with fresh monotonic sparse/dense marks. */
    publish(nullptr,nullptr);std::memset(bitmap,0,sizeof bitmap);
    std::memset(&summary.groups,0,sizeof summary.groups);
    std::memset(&summary.subgroups,0,sizeof summary.subgroups);
    publish(bitmap,&summary);
    for(unsigned i=0;i<20000;++i)mark(next());
    for(unsigned i=0;i<1024;++i)mark(0x800000u+i*128u);
    for(unsigned i=0;i<100000;++i){
        const uint32_t first=i%3==0?0x800000u+next()%0x20000u:next();
        const uint32_t len=i%5==0?next()%65536u:next()%2048u;
        const uint32_t last=len>UINT32_MAX-first?UINT32_MAX:first+len;
        check(bitmap,first,last);
    }
    threaded_publication();publish(nullptr,nullptr);
    std::printf("PASS: %llu exact indexed/flat/mismatched range comparisons, %llu direct leaf comparisons\n",checks,leaf_checks);
    return 0;
}
