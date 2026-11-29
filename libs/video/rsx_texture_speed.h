#ifndef PS3RECOMP_RSX_TEXTURE_SPEED_H
#define PS3RECOMP_RSX_TEXTURE_SPEED_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Full-span mutation detector, not a persistent shader/content identity.
 * Four independent word chains expose instruction-level parallelism.
 * Every byte contributes, including unaligned input and a partial tail. */
static inline uint64_t rsx_texture_hash_round(uint64_t h, uint64_t word)
{
    h = (h ^ word) * 1099511628211ull;
    return (h << 23) | (h >> 41);
}

static inline uint64_t rsx_texture_hash_parallel(const void* data, size_t n)
{
    const unsigned char* p=(const unsigned char*)data;
    const uint64_t prime=1099511628211ull;
    uint64_t a=1469598103934665603ull,b=7809847782465536322ull;
    uint64_t c=0x9e3779b97f4a7c15ull,d=0xd6e8feb86659fd93ull;
    size_t i=0;
    for (; n-i>=32; i+=32) {
        uint64_t w,x,y,z;
        memcpy(&w,p+i,8);memcpy(&x,p+i+8,8);
        memcpy(&y,p+i+16,8);memcpy(&z,p+i+24,8);
        a=rsx_texture_hash_round(a,w);b=rsx_texture_hash_round(b,x);
        c=rsx_texture_hash_round(c,y);d=rsx_texture_hash_round(d,z);
    }
    a=rsx_texture_hash_round(a,b);a=rsx_texture_hash_round(a,c);a=rsx_texture_hash_round(a,d);
    for (; n-i>=8; i+=8) {
        uint64_t w;memcpy(&w,p+i,8);a=rsx_texture_hash_round(a,w);
    }
    for (; i<n; ++i) a=(a^p[i])*prime;
    a=(a^(uint64_t)n)*prime;
    a^=a>>33;a*=0xff51afd7ed558ccdull;
    a^=a>>33;a*=0xc4ceb9fe1a85ec53ull;
    return a^(a>>33);
}

/* Intrusive LRU order by slot. A zero-initialized list belongs to one
 * cache lifetime; touching a failed replacement is forbidden. */
#define RSX_TEXTURE_LRU_SLOTS 1024u
typedef struct {
    uint32_t first,last;
    uint32_t prev[RSX_TEXTURE_LRU_SLOTS],next[RSX_TEXTURE_LRU_SLOTS];
} rsx_texture_lru;
static inline void rsx_texture_lru_touch(rsx_texture_lru* l, uint32_t slot)
{
    uint32_t id=slot+1u, p=l->prev[slot], n=l->next[slot];
    if (l->last==id) return;
    if (p) l->next[p-1u]=n;
    else if (l->first==id) l->first=n;
    if (n) l->prev[n-1u]=p;
    l->prev[slot]=l->last;l->next[slot]=0;
    if (l->last) l->next[l->last-1u]=id;
    else l->first=id;
    l->last=id;
}
#endif
