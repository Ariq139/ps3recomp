#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <time.h>
#include "../runtime/spu/spu_coh_bitmap.h"
typedef struct {unsigned notifies;} spu_context;
static unsigned char bitmap[1u<<22];
static spu_coh_summary summary={bitmap,{0},{0}};
static unsigned lock;
static inline void spu_lockline_lock(void){while(__atomic_exchange_n(&lock,1,__ATOMIC_ACQUIRE)){} }
static inline void spu_lockline_unlock(void){__atomic_store_n(&lock,0,__ATOMIC_RELEASE);}
static inline void spu_coh_notify_write_except(uint32_t ea,const void* self){(void)ea;((spu_context*)self)->notifies++;}
static inline void mfc_copy_bytes(void* dst,const void* src,uint32_t size){switch(size){case 16:memcpy(dst,src,16);return;case 32:memcpy(dst,src,32);return;case 64:memcpy(dst,src,64);return;case 128:memcpy(dst,src,128);return;default:memcpy(dst,src,size);}}
#include "../runtime/spu/spu_dma_single_put.h"
/* Baseline's general uncoalesced path, exact pre/post reservation tests and
 * lock scope. The benchmark excludes getenv and the optional run merging. */
static inline void old_put(spu_context* spu,uint32_t ea,uint8_t* dst,const uint8_t* src,uint32_t size){
 uint32_t a0=ea&~127u,a1=(ea+size-1u)&~127u;
 int reserved=spu_coh_next_reserved(a0,a1)!=UINT32_MAX;
 if(reserved&&a0!=a1){
  uint64_t locked_lines[3]={0,0,0};unsigned i=0;
  for(uint32_t a=a0;;a+=128,i++){
   uint32_t lo=a>ea?a-ea:0,hi=a+128u-ea<size?a+128u-ea:size;
   if(spu_coh_line_reserved(a))locked_lines[i>>6]|=1ull<<(i&63u);else memcpy(dst+lo,src+lo,hi-lo);
   if(a==a1)break;
  }
  spu_lockline_lock();i=0;
  for(uint32_t a=a0;;a+=128,i++){
   uint32_t lo=a>ea?a-ea:0,hi=a+128u-ea<size?a+128u-ea:size;
   if((locked_lines[i>>6]>>(i&63u))&1u){memcpy(dst+lo,src+lo,hi-lo);spu_coh_notify_write_except(a,spu);}
   else if(spu_coh_line_reserved(a))spu_coh_notify_write_except(a,spu);
   if(a==a1)break;
  }spu_lockline_unlock();
 }else if(reserved){spu_lockline_lock();mfc_copy_bytes(dst,src,size);if(spu_coh_line_reserved(a0))spu_coh_notify_write_except(a0,spu);spu_lockline_unlock();}
 else{mfc_copy_bytes(dst,src,size);uint32_t a=spu_coh_next_reserved(a0,a1);while(a!=UINT32_MAX){spu_lockline_lock();spu_coh_notify_write_except(a,spu);spu_lockline_unlock();if(a==a1)break;a=spu_coh_next_reserved(a+128u,a1);}}
}
static inline void new_put(spu_context* spu,uint32_t ea,uint8_t* dst,const uint8_t* src,uint32_t size){
 if(mfc_put_fits_single_line(ea,size)){mfc_copy_put_single(spu,ea&~127u,dst,src,size);return;}old_put(spu,ea,dst,src,size);
}
#define N 2048u
#define ROUNDS 1000000u
static uint32_t eas[N],sizes[N];
static unsigned char src[16384],dst[16384];
static volatile uint64_t sink;
static uint32_t rng=0x7317b094;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
#define RUN(n) static __attribute__((noinline)) uint64_t run_##n(void){spu_context ctx={0};uint64_t sum=0;for(unsigned i=0;i<ROUNDS;i++){unsigned k=i&(N-1);n##_put(&ctx,eas[k],dst,src,sizes[k]);sum+=dst[i%sizes[k]];__asm__ volatile("":::"memory");}return sum+ctx.notifies;}
RUN(old) RUN(new)
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double bench(uint64_t(*f)(void),uint64_t ref){double t=now();uint64_t s=f();double dt=now()-t;assert(s==ref);sink=s;return dt*1e9/ROUNDS;}
int main(void){
 __atomic_store_n(&g_spu_coh_bits,bitmap,__ATOMIC_RELEASE);__atomic_store_n(&g_spu_coh_summary,&summary,__ATOMIC_RELEASE);
 for(unsigned i=0;i<sizeof src;i++)src[i]=(unsigned char)next();
 for(unsigned i=0;i<256;i++)spu_coh_bitmap_mark_indexed(bitmap,&summary,(0x200000u+i*1024u+128u)>>7);
 for(unsigned i=0;i<2048;i++)spu_coh_bitmap_mark_indexed(bitmap,&summary,(0x400000u+i*128u)>>7);
 for(unsigned scenario=0;scenario<3;scenario++)for(unsigned span=0;span<4;span++){
  for(unsigned i=0;i<N;i++){
   eas[i]=scenario*0x200000u+(next()%192u)*1024u+(next()%8)*128u;
   unsigned kind=span==3?next()%3:span;
   sizes[i]=kind==0?16u:kind==1?128u:1024u;
  }
  uint64_t ref=run_old();assert(run_new()==ref);
  for(unsigned p=0;p<7;p++){double v[2];for(unsigned j=0;j<2;j++){unsigned k=(p+j)&1;v[k]=bench(k?run_new:run_old,ref);}printf("%u %u %u %.3f %.3f\n",scenario,span,p,v[0],v[1]);}
 }
 return 0;
}
