#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "spu_lookup_victim_cache.h"
struct spu_reg_entry { uint32_t addr; uint32_t value; int image_id; };
#define SLOTS 256u
#define MASK (SLOTS-1u)
static spu_lookup_cache_entry primary[SLOTS];
#if PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE
static spu_lookup_cache_entry victim[SLOTS];
#endif
#define HASH_SIZE 131072u
#define MAX_ENTRIES 262144u
static uint32_t heads[HASH_SIZE], tails[HASH_SIZE], next[MAX_ENTRIES];
static struct spu_reg_entry registry[MAX_ENTRIES];
static uint32_t count;
static void reg(uint32_t addr, int image, uint32_t value) {
    uint32_t h = ((addr >> 2) * 2654435761u) & (HASH_SIZE - 1u);
    uint32_t i = count++;
    if(!heads[h]) heads[h] = i+1; else next[tails[h]-1] = i+1;
    tails[h] = i+1; registry[i]=(struct spu_reg_entry){addr,value,image};
}
static unsigned long misses;
static inline uint32_t lookup(uint32_t addr, int image) {
    spu_lookup_cache_entry* p = &primary[((addr >> 2) ^ ((uint32_t)image * 0x9E3779B1u)) & MASK];
    const struct spu_reg_entry* match = NULL;
    if (spu_lookup_cache_matches(p, count+1, addr, image)) { match=p->match; goto found; }
#if PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE
    const spu_lookup_cache_entry* v = spu_lookup_victim_probe(victim, MASK, p, count+1, addr, image);
    if (v) { match=v->match; goto found; }
#endif
    ++misses;
    for(uint32_t n=heads[((addr>>2)*2654435761u)&(HASH_SIZE-1u)];n;n=next[n-1]){
        const struct spu_reg_entry* r=&registry[n-1];
        if(r->addr==addr && (!image || !r->image_id || r->image_id==image)){match=r;break;}
    }
    *p=(spu_lookup_cache_entry){count+1,addr,image,match};
found:
    return match?match->value:0;
}
#define N 65536u
#define ROUNDS 32u
static uint32_t addrs[N]; static int images[N];
static uint32_t rand32(uint32_t* r) { *r ^= *r<<13; *r ^= *r>>17; *r ^= *r<<5; return *r; }
static uint64_t ns(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;}
static volatile uint64_t sink;
int main(void){
    for(int image=1;image<=32;image++)for(uint32_t j=0;j<2048;j++)reg(j*128u,image,image*2048+j+1);
    for(int image=1;image<=4;image++)for(uint32_t j=0;j<256;j++)if(j%32)reg(0x4000+j*4,image,image*2048+j+1);
    const char* names[]={"single","strided_128","aligned_1k","aligned_2k","random_hot_64","random_hot_256","mixed_images","wide_2048","negative","dense_64","dense_256","dense_mixed"};
    for(unsigned p=0;p<12;p++){
        uint32_t seed=0x1246e9du, hot[256];int hi[256];
        for(unsigned i=0;i<256;i++){hot[i]=(rand32(&seed)%2048)*128;hi[i]=1+rand32(&seed)%32;}
        for(unsigned i=0;i<N;i++){
            uint32_t a=0,k=rand32(&seed);int im=29;
            switch(p){
                case 0:a=0;break;
                case 1:a=(i%64)*128;break;
                case 2:a=(i%64)*1024;break;
                case 3:a=(i%64)*2048;break;
                case 4:a=hot[k%64];break;
                case 5:a=hot[k%256];break;
                case 6:a=hot[k%128];im=hi[k%128];break;
                case 7:a=(k%2048)*128;break;
                case 8:a=hot[k%64]+4;break;
                case 9:a=0x4000+(i%64)*4;break;
                case 10:a=0x4000+(i%256)*4;break;
                case 11:a=0x4000+(k%256)*4;im=1+hi[(k>>8)%256]%4;break;
            }
            addrs[i]=a;images[i]=im;
        }
        memset(primary,0,sizeof(primary));
#if PS3RECOMP_SPU_LOOKUP_VICTIM_CACHE
        memset(victim,0,sizeof(victim));
#endif
        misses=0;
        uint64_t total=0;
        for(unsigned i=0;i<N;i++)total+=lookup(addrs[i],images[i]);
        misses=0;uint64_t start=ns();
        for(unsigned r=0;r<ROUNDS;r++)for(unsigned i=0;i<N;i++)total+=lookup(addrs[i],images[i]);
        uint64_t end=ns();sink=total;
        printf("%s,%.3f,%.6f,%llu\n",names[p],(double)(end-start)/(N*ROUNDS),(double)misses/(N*ROUNDS),(unsigned long long)total);
    }
}
