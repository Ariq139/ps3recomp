#ifndef PS3RECOMP_SYS_MEMORY_RELEASE_HINT_H
#define PS3RECOMP_SYS_MEMORY_RELEASE_HINT_H
/* A token is only a validated slot hint, never an allocation identity or
 * permission. No retired allocation remains active or charged. */
static inline int sys_mem_release_slot(const sys_mem_alloc_info* entries,
    unsigned count, uint32_t addr, uint32_t hint)
{
    if (hint && hint <= count) {
        const sys_mem_alloc_info* a = &entries[hint-1];
        if (a->active && a->kind == SYS_MEM_ALLOC_KIND_MEMORY && a->addr == addr)
            return (int)(hint-1);
    }
    for (unsigned i = 0; i < count; ++i) {
        const sys_mem_alloc_info* a = &entries[i];
        if (a->active && a->kind == SYS_MEM_ALLOC_KIND_MEMORY && a->addr == addr)
            return (int)i;
    }
    return -1;
}
#endif
