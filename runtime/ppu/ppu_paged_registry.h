#ifndef PS3RECOMP_PPU_PAGED_REGISTRY_H
#define PS3RECOMP_PPU_PAGED_REGISTRY_H
#include <stdint.h>
#include <stddef.h>
#include <new>

/* Sparse shadow of the authoritative hash registry. Only aligned addresses
 * are indexed; allocation failure, budget exhaustion, and unusual null
 * registration leave lookup to the hash table. Registration is serialized
 * at boot, just as for the hash table. Leaves live for the registry lifetime.
 * 16 KiB guest pages: 2 MiB top level on x64, at most 64 MiB of leaves. */
template<class Fn, unsigned MaxLeaves = 2048>
class PpuPagedRegistry {
    static constexpr unsigned PAGE_SHIFT = 14;
    static constexpr unsigned ROOT_COUNT = 1u << (32 - PAGE_SHIFT);
    static constexpr unsigned SLOT_COUNT = 1u << (PAGE_SHIFT - 2);
    struct Leaf { Fn slots[SLOT_COUNT]; };
    Leaf* root_[ROOT_COUNT]{};
    unsigned leaves_ = 0;
    bool enabled_ = true;
public:
    PpuPagedRegistry() = default;
    PpuPagedRegistry(const PpuPagedRegistry&) = delete;
    PpuPagedRegistry& operator=(const PpuPagedRegistry&) = delete;
    ~PpuPagedRegistry() { for (auto p : root_) delete p; }
    void record(uint32_t addr, Fn fn) {
        // Legacy null insertion may create a probe-chain hole in the hash.
        // Do not let the shadow make entries visible which it cannot find.
        if (!fn) { enabled_ = false; return; }
        if (!enabled_ || (addr & 3u)) return;
        Leaf*& leaf = root_[addr >> PAGE_SHIFT];
        if (!leaf) {
            if (leaves_ == MaxLeaves) return;
            leaf = new (std::nothrow) Leaf{};
            if (!leaf) return;
            ++leaves_;
        }
        leaf->slots[(addr >> 2) & (SLOT_COUNT - 1)] = fn;
    }
    Fn lookup(uint32_t addr) const {
        if (!enabled_ || (addr & 3u)) return nullptr;
        const Leaf* leaf = root_[addr >> PAGE_SHIFT];
        return leaf ? leaf->slots[(addr >> 2) & (SLOT_COUNT - 1)] : nullptr;
    }
    unsigned allocated_leaves() const { return leaves_; }
};
#endif
