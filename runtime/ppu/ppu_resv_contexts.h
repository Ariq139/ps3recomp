#ifndef PS3RECOMP_PPU_RESV_CONTEXTS_H
#define PS3RECOMP_PPU_RESV_CONTEXTS_H
#include <stdint.h>
/* Owner-host-thread table; pointers are identities only, never dereferenced.
 * Context teardown must call done. Overflow disables the scan-elision proof
 * globally instead of risking an uncounted reservation. */
#define PPU_RESV_CONTEXT_SLOTS 16u
typedef struct { const void* ctx; uint32_t line; } ppu_resv_context_entry;
typedef struct { ppu_resv_context_entry entries[PPU_RESV_CONTEXT_SLOTS]; } ppu_resv_context_table;
static inline ppu_resv_context_entry* ppu_resv_context_find(ppu_resv_context_table* t,const void* ctx,int create)
{
    if (!ctx) return 0;
    ppu_resv_context_entry* empty=0;
    for(unsigned i=0;i<PPU_RESV_CONTEXT_SLOTS;++i) {
        ppu_resv_context_entry* e=&t->entries[i];
        if(e->ctx==ctx)return e;
        if(!e->ctx && !empty)empty=e;
    }
    return create?empty:0;
}
#endif
