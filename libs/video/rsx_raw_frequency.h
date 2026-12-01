#ifndef PS3RECOMP_RSX_RAW_FREQUENCY_H
#define PS3RECOMP_RSX_RAW_FREQUENCY_H
#include <stdint.h>

/* Every actual vertex ID lies in [lo,hi]. For modulo addressing a
 * non-wrapping interval only needs its own remainder interval, not the
 * entire instance-template prefix. A wrap needs the full period.
 * Frequency zero and divide-by-one remain ordinary vertex arrays. */
static inline void rsx_raw_frequency_range(uint32_t lo, uint32_t hi,
    uint32_t frequency, uint32_t modulo, int tight,
    uint32_t* first, uint32_t* last)
{
    *first = lo;
    *last = hi;
    if (!frequency || (frequency == 1u && !modulo)) return;
    if (!modulo) {
        *first = lo / frequency;
        *last = hi / frequency;
    } else if (tight && lo / frequency == hi / frequency) {
        *first = lo % frequency;
        *last = hi % frequency;
    } else {
        *first = 0;
        *last = hi < frequency ? hi : frequency - 1u;
    }
}

/* For a 20-bit based index, modulo 2^k commutes with addition of any
 * multiple of 2^k and with the 20-bit wrap. In particular modulo one
 * always selects element zero. Do not infer equivalence for division,
 * non-power-of-two frequencies or a misaligned base. */
static inline int rsx_raw_based_modulo_compatible(uint32_t base,
    uint32_t frequency, uint32_t modulo)
{
    return modulo && frequency && frequency <= 0x100000u &&
        !(frequency & (frequency - 1u)) && !(base & (frequency - 1u));
}

#endif
