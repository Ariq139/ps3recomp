#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../runtime/ppu/ppu_vmx_permute.h"

static uint32_t rng = 0x12345678u;
static uint8_t random_byte(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (uint8_t)rng;
}
int main(void)
{
    for (unsigned n = 0; n < 4096; ++n) {
        uint8_t original[4][16], expected[16];
        for (unsigned r = 0; r < 4; ++r)
            for (unsigned i = 0; i < 16; ++i)
                original[r][i] = random_byte();
        if (n < 256) for (unsigned i = 0; i < 16; ++i)
            original[2][i] = (uint8_t)(n + i);
        /* Unaligned inputs and destination; all source/destination aliases. */
        for (unsigned d = 0; d < 4; ++d) {
            uint8_t work[4][17];
            for (unsigned r = 0; r < 4; ++r) memcpy(work[r]+1, original[r], 16);
            for (unsigned i = 0; i < 16; ++i) {
                unsigned s = original[2][i] & 31u;
                expected[i] = original[s / 16][s % 16];
            }
            vmx_vperm(work[d]+1, work[0]+1, work[1]+1, work[2]+1);
            assert(!memcmp(work[d]+1, expected, 16));
            for (unsigned r = 0; r < 4; ++r)
                if (r != d) assert(!memcmp(work[r]+1, original[r], 16));
        }
    }
#if defined(PPU_VMX_PERMUTE_SSSE3)
    puts("VMX vperm SSSE3 PASS");
#elif defined(PPU_VMX_PERMUTE_NEON)
    puts("VMX vperm NEON PASS");
#else
    puts("VMX vperm scalar PASS");
#endif
    return 0;
}
