#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../runtime/spu/spu_overlay_sig_index.h"

static spu_ovl_sig_index index_;
static uint8_t sigs[128][16];
static void key(uint8_t out[16], unsigned n)
{
    for (unsigned i = 0; i < 16; ++i) out[i] = (uint8_t)(n*17u+i*31u);
    out[0] = (uint8_t)n; out[1] = (uint8_t)(n >> 8);
}
int main(void)
{
    /* Deliberately fill a single initial bucket with distinct signatures. */
    unsigned n = 0, candidate = 0;
    while (n < 128 && candidate < 1000000u) {
        uint8_t sig[16]; key(sig, candidate++);
        if (spu_ovl_sig_hash(sig) != 0) continue;
        int duplicate = 0;
        for (unsigned j = 0; j < n; ++j) if (!memcmp(sigs[j],sig,16)) duplicate=1;
        if (duplicate) continue;
        memcpy(sigs[n], sig, 16);
        assert(spu_ovl_sig_insert(&index_, sig, n));
        assert(spu_ovl_sig_find(&index_, sig, n) == -1);
        assert(spu_ovl_sig_find(&index_, sig, n+1u) == (int)n);
        ++n;
    }
    assert(n == 128);
    for (unsigned i = 0; i < n; ++i) {
        assert(spu_ovl_sig_find(&index_, sigs[i], n) == (int)i);
        assert(spu_ovl_sig_find(&index_, sigs[i], i) == -1);
        assert(spu_ovl_sig_insert(&index_, sigs[i], n+i));
        assert(spu_ovl_sig_find(&index_, sigs[i], n+i+1u) == (int)i);
    }
    uint8_t miss[16]; memset(miss, 0xff, sizeof miss);
    assert(spu_ovl_sig_find(&index_, miss, n) == -1);
    puts("overlay signature index: collisions, exact matches, duplicate precedence, publication bounds PASS");
    return 0;
}
