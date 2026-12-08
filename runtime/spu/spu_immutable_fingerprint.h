#ifndef PS3RECOMP_SPU_IMMUTABLE_FINGERPRINT_H
#define PS3RECOMP_SPU_IMMUTABLE_FINGERPRINT_H
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

/* A cache belongs to one immutable, lifetime-pinned image, never an EA.
 * First-use races may compute twice, but publish the same full-image hash.
 * No worker waits for another worker to finish hashing. */
typedef struct spu_immutable_fingerprint {
    atomic_uint ready;
    atomic_uint_fast64_t value;
    atomic_uint_fast64_t dispatch_token; /* owning registry epoch and slot */
} spu_immutable_fingerprint;

static inline void spu_immutable_fingerprint_init(spu_immutable_fingerprint* f)
{
    atomic_init(&f->ready, 0u);
    atomic_init(&f->value, 0u);
    atomic_init(&f->dispatch_token, 0u);
}

static inline uint64_t spu_immutable_fingerprint_get(spu_immutable_fingerprint* f,
    const void* bytes, size_t size, uint64_t (*hash)(const void*, size_t))
{
    if (atomic_load_explicit(&f->ready, memory_order_acquire))
        return atomic_load_explicit(&f->value, memory_order_relaxed);
    uint64_t value = hash(bytes, size);
    atomic_store_explicit(&f->value, value, memory_order_relaxed);
    atomic_store_explicit(&f->ready, 1u, memory_order_release);
    return value;
}
#endif
