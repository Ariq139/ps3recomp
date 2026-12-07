#ifndef PS3RECOMP_JQ_ID_INDEX_H
#define PS3RECOMP_JQ_ID_INDEX_H
#include <stdint.h>
/* Exact (ID, array slot) pairs. Duplicate IDs after wrap are allowed;
 * lookup returns the lowest original slot. Reinsert the deletion cluster
 * to avoid tombstones. There are at most 256 occupied entries. */
#define JQ_ID_INDEX_CAP 512u
typedef struct { uint32_t id,slot; } JqIdEntry;
typedef struct { JqIdEntry entries[JQ_ID_INDEX_CAP]; int disabled; } JqIdIndex;
static inline uint32_t jq_id_home(uint32_t id)
{
    return (uint32_t)(id*2654435761u) >> 23;
}
static inline void jq_id_insert(JqIdIndex* m,uint32_t id,uint32_t slot)
{
    if(!id || m->disabled) return;
    uint32_t i=jq_id_home(id);
    for(uint32_t n=0;n<JQ_ID_INDEX_CAP;n++,i=(i+1)&(JQ_ID_INDEX_CAP-1)) {
        JqIdEntry* e=&m->entries[i];
        if(!e->id || (e->id==id && e->slot==slot)) {
            e->id=id; e->slot=slot; return;
        }
    }
    m->disabled=1;
}
static inline void jq_id_remove(JqIdIndex* m,uint32_t id,uint32_t slot)
{
    if(!id || m->disabled) return;
    uint32_t i=jq_id_home(id);
    for(uint32_t n=0;n<JQ_ID_INDEX_CAP;n++,i=(i+1)&(JQ_ID_INDEX_CAP-1)) {
        JqIdEntry* e=&m->entries[i];
        if(!e->id) { m->disabled=1; return; }
        if(e->id==id && e->slot==slot) {
            e->id=0;
            for(uint32_t j=(i+1)&(JQ_ID_INDEX_CAP-1),k=0;
                k<JQ_ID_INDEX_CAP-1 && m->entries[j].id;
                j=(j+1)&(JQ_ID_INDEX_CAP-1),k++) {
                JqIdEntry moved=m->entries[j]; m->entries[j].id=0;
                jq_id_insert(m,moved.id,moved.slot);
            }
            return;
        }
    }
    m->disabled=1;
}
/* -2 means fallback, -1 is a definitive absence. */
static inline int jq_id_find(const JqIdIndex* m,uint32_t id)
{
    if(!id || m->disabled) return -2;
    int best=-1;
    uint32_t i=jq_id_home(id);
    for(uint32_t n=0;n<JQ_ID_INDEX_CAP;n++,i=(i+1)&(JQ_ID_INDEX_CAP-1)) {
        const JqIdEntry* e=&m->entries[i];
        if(!e->id) return best;
        if(e->id==id && (best<0 || e->slot<(uint32_t)best)) best=(int)e->slot;
    }
    return -2;
}
#endif
