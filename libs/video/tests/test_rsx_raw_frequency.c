#include "rsx_raw_frequency.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    uint32_t seed = 0xa7c8123du;
    unsigned ranges = 0, invariants = 0;
    for (unsigned run = 0; run < 20000; ++run) {
        seed = seed * 1664525u + 1013904223u;
        const uint32_t lo = seed & 0xfffffu;
        const uint32_t hi = lo + (seed >> 20) % 63u;
        const uint32_t freq = (seed >> 9) % 2048u;
        for (unsigned modulo = 0; modulo < 2; ++modulo) {
            uint32_t old_lo, old_hi, new_lo, new_hi, ref_lo = UINT32_MAX, ref_hi = 0;
            rsx_raw_frequency_range(lo, hi, freq, modulo, 0, &old_lo, &old_hi);
            rsx_raw_frequency_range(lo, hi, freq, modulo, 1, &new_lo, &new_hi);
            for (uint32_t v = lo; v <= hi; ++v) {
                const uint32_t e = !freq ? v : modulo ? v % freq : v / freq;
                if (e < ref_lo) ref_lo = e;
                if (e > ref_hi) ref_hi = e;
                assert(e >= new_lo && e <= new_hi);
            }
            assert(new_lo >= old_lo && new_hi <= old_hi);
            assert(new_lo == ref_lo && new_hi == ref_hi);
            ++ranges;
        }
        /* Compare pre-base and post-base modulo at the 20-bit boundary
         * and across the unsigned 32-bit addition wrap. */
        for (unsigned power = 0; power <= 20; ++power) {
            const uint32_t freq2 = 1u << power;
            const uint32_t base = seed & ~(freq2 - 1u);
            const uint32_t index = (seed * 0x9e3779b9u) ^ 0x000fffffu;
            assert(rsx_raw_based_modulo_compatible(base, freq2, 1));
            assert(index % freq2 == ((index + base) & 0xfffffu) % freq2);
            assert(!rsx_raw_based_modulo_compatible(base, freq2, 0));
            if (freq2 > 1u)
                assert(!rsx_raw_based_modulo_compatible(base | 1u, freq2, 1));
            ++invariants;
        }
    }
    assert(!rsx_raw_based_modulo_compatible(3u, 3u, 1));
    assert(!rsx_raw_based_modulo_compatible(0u, 0u, 1));
    assert(!rsx_raw_based_modulo_compatible(0u, 0x200000u, 1));
    uint32_t lo, hi;
    rsx_raw_frequency_range(1000, 1005, 1024, 1, 1, &lo, &hi);
    assert(lo == 1000 && hi == 1005);
    rsx_raw_frequency_range(1022, 1026, 1024, 1, 1, &lo, &hi);
    assert(lo == 0 && hi == 1023);
    printf("raw frequency: %u range comparisons, %u based-modulo invariants passed\n",
           ranges, invariants);
    return 0;
}
