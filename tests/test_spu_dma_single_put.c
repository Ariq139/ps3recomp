/* Exercise the production single-line helper with the actual reservation
 * bitmap and an ordered mock copy/lock/notification trace. No live DMA. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/spu/spu_coh_bitmap.h"

typedef struct { unsigned cookie; } spu_context;
static spu_context issuer={0x63u};
static unsigned char bitmap[1u<<22],other[sizeof bitmap];
static spu_coh_summary summary={bitmap,{0},{0}};
static uint8_t src[128],dst[128];
static uint32_t line;
static unsigned mode,mark_during_copy,locked,events[8],nevents;
enum { EV_LOCK=1,EV_COPY_UNLOCKED,EV_COPY_LOCKED,EV_NOTIFY,EV_UNLOCK };
static void event(unsigned e){assert(nevents<8);events[nevents++]=e;}
static void mark(void){
    unsigned char* bits=mode==3?other:bitmap;
    spu_coh_bitmap_mark_indexed(bits,(mode==0||mode==2)?&summary:NULL,line>>7);
    if(mode==0){
        __atomic_store_n(&g_spu_coh_summary,&summary,__ATOMIC_RELEASE);
        __atomic_store_n(&g_spu_coh_bits,bitmap,__ATOMIC_RELEASE);
    }
}
static inline void spu_lockline_lock(void){assert(!locked);locked=1;event(EV_LOCK);}
static inline void spu_lockline_unlock(void){assert(locked);locked=0;event(EV_UNLOCK);}
static inline void spu_coh_notify_write_except(uint32_t ea,const void* self){
    assert(locked&&ea==line&&self==&issuer&&issuer.cookie==0x63u);event(EV_NOTIFY);
}
static inline void mfc_copy_bytes(void* to,const void* from,uint32_t size){
    event(locked?EV_COPY_LOCKED:EV_COPY_UNLOCKED);
    memcpy(to,from,size);
    if(mark_during_copy)mark();
}
#include "../runtime/spu/spu_dma_single_put.h"

/* Previous single-line branches of mfc_copy_put. Its two batch-mode
 * settings have identical lock scope for a single notification. */
static void old_put(uint32_t ea,uint32_t size){
    const uint32_t a=ea&~127u;
    const int span_reserved=spu_coh_next_reserved(a,a)!=UINT32_MAX;
    if(span_reserved){
        spu_lockline_lock();mfc_copy_bytes(dst+(ea&127u),src+(ea&127u),size);
        if(spu_coh_line_reserved(a))spu_coh_notify_write_except(a,&issuer);
        spu_lockline_unlock();
    }else{
        mfc_copy_bytes(dst+(ea&127u),src+(ea&127u),size);
        const uint32_t found=spu_coh_next_reserved(a,a);
        if(found!=UINT32_MAX){spu_lockline_lock();spu_coh_notify_write_except(found,&issuer);spu_lockline_unlock();}
    }
}
static void reset(unsigned m,unsigned initial,unsigned fresh,uint32_t a){
    mode=m;line=a;mark_during_copy=fresh;locked=nevents=0;memset(events,0,sizeof events);
    memset(dst,0xa5,sizeof dst);
    /* Isolated sequential bitmap lifetimes. Keep an unrelated line marked in
     * the same byte and a conservative summary of both adjacent lines. */
    const uint32_t leaf=line>>10,bit=(line>>7)&7u;
    const unsigned char neighbor=(unsigned char)(1u<<(bit^1u));
    __atomic_store_n(&bitmap[leaf],0,__ATOMIC_RELAXED);
    __atomic_store_n(&other[leaf],0,__ATOMIC_RELAXED);
    spu_coh_bitmap_mark_indexed(bitmap,&summary,(line>>7)^1u);
    __atomic_store_n(&other[leaf],neighbor,__ATOMIC_RELAXED);
    __atomic_store_n(&g_spu_coh_summary,m==0||m==1?NULL:&summary,__ATOMIC_RELEASE);
    __atomic_store_n(&g_spu_coh_bits,m==0?NULL:m==3?other:bitmap,__ATOMIC_RELEASE);
    if(initial)mark();
}
static void check(uint32_t ea,uint32_t size,unsigned m,unsigned initial,unsigned fresh){
    unsigned before_events[8],before_n;uint8_t before_dst[128];
    assert(mfc_put_fits_single_line(ea,size));
    reset(m,initial,fresh,ea&~127u);old_put(ea,size);assert(!locked);
    before_n=nevents;memcpy(before_events,events,sizeof events);memcpy(before_dst,dst,sizeof dst);
    reset(m,initial,fresh,ea&~127u);
    mfc_copy_put_single(&issuer,ea&~127u,dst+(ea&127u),src+(ea&127u),size);
    assert(!locked&&nevents==before_n&&!memcmp(before_events,events,sizeof events));
    assert(!memcmp(before_dst,dst,sizeof dst));
    unsigned off=ea&127u;
    for(unsigned i=0;i<128;i++)assert(dst[i]==(i>=off&&i-off<size?src[i]:0xa5u));
    if(initial){assert(nevents==4&&events[0]==EV_LOCK&&events[1]==EV_COPY_LOCKED&&events[2]==EV_NOTIFY&&events[3]==EV_UNLOCK);}
    else if(fresh){assert(nevents==4&&events[0]==EV_COPY_UNLOCKED&&events[1]==EV_LOCK&&events[2]==EV_NOTIFY&&events[3]==EV_UNLOCK);}
    else assert(nevents==1&&events[0]==EV_COPY_UNLOCKED);
}
int main(void){
    for(unsigned i=0;i<128;i++)src[i]=(uint8_t)(i*13u+17u);
    const uint32_t lines[]={0,0x003fff80u,0x00400000u,0xffffff80u};
    unsigned long long cases=0,guards=0;
    for(unsigned k=0;k<sizeof(lines)/sizeof(lines[0]);k++)for(unsigned off=0;off<128;off++){
        const uint32_t ea=lines[k]+off;
        for(unsigned size=0;size<=256;size++){
            assert(mfc_put_fits_single_line(ea,size)==(size!=0&&(uint64_t)ea+size-1u<=(uint64_t)lines[k]+127u));++guards;
        }
        assert(!mfc_put_fits_single_line(ea,UINT32_MAX));++guards;
        for(unsigned size=1;size<=128-off;size++)for(unsigned m=0;m<4;m++)for(unsigned initial=0;initial<2;initial++)for(unsigned fresh=0;fresh<2;fresh++){
            /* Mode zero models first publication only. */
            if(m==0&&initial)continue;
            check(ea,size,m,initial,fresh);++cases;
        }
    }
    printf("PASS: %llu single-line PUT payload/event comparisons, %llu containment guards\n",cases,guards);
    return 0;
}
