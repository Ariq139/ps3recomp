#ifndef PS3RECOMP_SPU_DMA_SINGLE_PUT_H
#define PS3RECOMP_SPU_DMA_SINGLE_PUT_H

/* Test containment without forming a possibly wrapped EA+size. */
static inline int mfc_put_fits_single_line(uint32_t ea,uint32_t size)
{
    return size && size <= 128u - (ea & 127u);
}

/* Included after mfc_copy_bytes by spu_dma.h. Caller has already performed
 * the lockguard check and proved the complete nonempty PUT fits one 128-byte
 * reservation line. This is the single-line specialization of mfc_copy_put:
 * use the authoritative leaf instead of a range/hierarchy search. Preserve
 * the pre-copy acquire, fresh post-copy acquire, lock scope and issuer
 * exclusion. In particular, a line marked during an unlocked copy must
 * still be notified, not recopied. The caller publishes the PUT as before. */
static inline void mfc_copy_put_single(spu_context* spu,uint32_t line,
                                      uint8_t* dst,const uint8_t* src,uint32_t size)
{
    const int reserved=spu_coh_line_reserved(line);
    if (reserved) spu_lockline_lock();
    mfc_copy_bytes(dst,src,size);
    if (spu_coh_line_reserved(line)) {
        if (!reserved) spu_lockline_lock();
        spu_coh_notify_write_except(line,spu);
        if (!reserved) spu_lockline_unlock();
    }
    if (reserved) spu_lockline_unlock();
}
#endif
