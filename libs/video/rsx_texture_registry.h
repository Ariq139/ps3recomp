#ifndef PS3RECOMP_RSX_TEXTURE_REGISTRY_H
#define PS3RECOMP_RSX_TEXTURE_REGISTRY_H
#include <stdint.h>
#include <string.h>

#ifndef RSX_TEXTURE_REGISTRY_CAP
#define RSX_TEXTURE_REGISTRY_CAP 1024u
#endif
/* Exact keys; slots, not GPU handles, are indexed. The table is never
 * more than half occupied. No tombstones accumulate after evictions. */
#define RSX_TEXTURE_REGISTRY_BUCKETS (2u * RSX_TEXTURE_REGISTRY_CAP + 1u)
typedef struct {
    uint32_t location,offset,format,width,height,pitch,remap,cube,depth,levels;
} rsx_texture_key;
typedef struct {
    rsx_texture_key key;
    uint32_t prev,next; /* slot+1, zero = end */
    int used;
} rsx_texture_registry_slot;
typedef struct {
    uint32_t buckets[RSX_TEXTURE_REGISTRY_BUCKETS]; /* slot+1 */
    rsx_texture_registry_slot slots[RSX_TEXTURE_REGISTRY_CAP];
    uint32_t oldest,newest;
} rsx_texture_registry;
static inline int rsx_texture_key_equal(const rsx_texture_key* a,const rsx_texture_key* b)
{
    return a->location==b->location && a->offset==b->offset &&
        a->format==b->format && a->width==b->width && a->height==b->height &&
        a->pitch==b->pitch && a->remap==b->remap && a->cube==b->cube &&
        a->depth==b->depth && a->levels==b->levels;
}
static inline uint32_t rsx_texture_key_home(const rsx_texture_key* k)
{
    uint32_t h=2166136261u;
    const uint32_t words[]={k->location,k->offset,k->format,k->width,k->height,
                            k->pitch,k->remap,k->cube,k->depth,k->levels};
    for(unsigned i=0;i<sizeof words/sizeof words[0];++i) h=(h^words[i])*16777619u;
    h^=h>>16; h*=0x7feb352du; h^=h>>15;
    return h % RSX_TEXTURE_REGISTRY_BUCKETS;
}
static inline uint32_t rsx_texture_registry_next(uint32_t b)
{
    return ++b==RSX_TEXTURE_REGISTRY_BUCKETS?0:b;
}
static inline int rsx_texture_registry_find(const rsx_texture_registry* r,const rsx_texture_key* k)
{
    for(uint32_t b=rsx_texture_key_home(k);r->buckets[b];b=rsx_texture_registry_next(b)) {
        uint32_t i=r->buckets[b]-1;
        if(rsx_texture_key_equal(&r->slots[i].key,k)) return (int)i;
    }
    return -1;
}
static inline void rsx_texture_registry_insert_bucket(rsx_texture_registry* r,uint32_t i)
{
    uint32_t b=rsx_texture_key_home(&r->slots[i].key);
    while(r->buckets[b]) b=rsx_texture_registry_next(b);
    r->buckets[b]=i+1;
}
static inline void rsx_texture_registry_unlink(rsx_texture_registry* r,uint32_t i)
{
    rsx_texture_registry_slot* s=&r->slots[i];
    if(s->prev) r->slots[s->prev-1].next=s->next; else r->oldest=s->next;
    if(s->next) r->slots[s->next-1].prev=s->prev; else r->newest=s->prev;
    s->prev=s->next=0;
}
static inline void rsx_texture_registry_append(rsx_texture_registry* r,uint32_t i)
{
    rsx_texture_registry_slot* s=&r->slots[i];
    s->prev=r->newest; s->next=0;
    if(r->newest) r->slots[r->newest-1].next=i+1; else r->oldest=i+1;
    r->newest=i+1;
}
static inline void rsx_texture_registry_touch(rsx_texture_registry* r,uint32_t i)
{
    if(r->newest==i+1 || !r->slots[i].used) return;
    rsx_texture_registry_unlink(r,i);
    rsx_texture_registry_append(r,i);
}
static inline int rsx_texture_registry_oldest(const rsx_texture_registry* r)
{
    return r->oldest?(int)(r->oldest-1):-1;
}
static inline void rsx_texture_registry_replace(rsx_texture_registry* r,uint32_t i,
                                                 const rsx_texture_key* k)
{
    rsx_texture_registry_slot* s=&r->slots[i];
    if(s->used) {
        uint32_t b=rsx_texture_key_home(&s->key);
        while(r->buckets[b] && r->buckets[b]!=i+1) b=rsx_texture_registry_next(b);
        if(r->buckets[b]) {
            r->buckets[b]=0;
            for(b=rsx_texture_registry_next(b);r->buckets[b];b=rsx_texture_registry_next(b)) {
                uint32_t moved=r->buckets[b]-1;
                r->buckets[b]=0;
                rsx_texture_registry_insert_bucket(r,moved);
            }
        }
        rsx_texture_registry_unlink(r,i);
    }
    s->key=*k; s->used=1;
    rsx_texture_registry_insert_bucket(r,i);
    rsx_texture_registry_append(r,i);
}
#endif
