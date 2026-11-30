#ifndef PS3RECOMP_RSX_D3D12_SRV_CACHE_H
#define PS3RECOMP_RSX_D3D12_SRV_CACHE_H

#include <stdint.h>
#include <string.h>
#include <d3d12.h>

#define D3D12_SRV_CACHE_SLOTS 2048u
#define D3D12_SRV_BATCH_MAX 20u
#define D3D12_SRV_HEAP_SLOTS (D3D12_SRV_CACHE_SLOTS + D3D12_SRV_BATCH_MAX)
typedef struct {
    ID3D12Resource* resource;
    D3D12_SHADER_RESOURCE_VIEW_DESC desc;
} rsx_d3d12_srv_request;
typedef struct {
    ID3D12Resource* resource;
    D3D12_SHADER_RESOURCE_VIEW_DESC desc;
    int valid;
} rsx_d3d12_cached_srv;

typedef struct {
    ID3D12DescriptorHeap* heap;
    rsx_d3d12_cached_srv entries[D3D12_SRV_CACHE_SLOTS];
    int attempted;
    uint64_t creates, copies, hits;
    uint16_t occupied[D3D12_SRV_CACHE_SLOTS];
    unsigned occupied_count;
    int sparse_reset, batch_pinset;
    uint64_t reset_slots;
} rsx_d3d12_srv_cache;

static inline void rsx_d3d12_srv_cache_reset(rsx_d3d12_srv_cache* cache)
{
    const unsigned count = cache->sparse_reset ? cache->occupied_count : D3D12_SRV_CACHE_SLOTS;
    cache->reset_slots += count;
    for (unsigned i = 0; i < count; i++) {
        rsx_d3d12_cached_srv* entry = &cache->entries[cache->sparse_reset ? cache->occupied[i] : i];
        if (entry->valid && entry->resource)
            entry->resource->lpVtbl->Release(entry->resource);
        entry->valid = 0;
        entry->resource = NULL;
    }
    cache->occupied_count = 0;
}

/* Only change policy after releasing entries tracked under the old mode. */
static inline void rsx_d3d12_srv_cache_configure(rsx_d3d12_srv_cache* cache, int sparse_reset)
{
    if (cache->sparse_reset != !!sparse_reset) {
        rsx_d3d12_srv_cache_reset(cache);
        cache->sparse_reset = !!sparse_reset;
    }
}

static inline void rsx_d3d12_srv_cache_shutdown(rsx_d3d12_srv_cache* cache)
{
    rsx_d3d12_srv_cache_reset(cache);
    if (cache->heap) cache->heap->lpVtbl->Release(cache->heap);
    memset(cache, 0, sizeof(*cache));
}

static inline int rsx_d3d12_srv_cache_prepare(rsx_d3d12_srv_cache* cache,
    ID3D12Device* device)
{
    if (!cache->attempted) {
        cache->attempted = 1;
        D3D12_DESCRIPTOR_HEAP_DESC hd = {0};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.NumDescriptors = D3D12_SRV_HEAP_SLOTS;
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        (void)device->lpVtbl->CreateDescriptorHeap(
            device, &hd, &IID_ID3D12DescriptorHeap, (void**)&cache->heap);
    }
    return cache->heap != NULL;
}

static inline unsigned rsx_d3d12_srv_index(ID3D12Resource* resource,
    const D3D12_SHADER_RESOURCE_VIEW_DESC* desc)
{
    const uint64_t pointer = (uint64_t)(uintptr_t)resource;
    return (unsigned)((pointer >> 4) ^ (pointer >> 32) ^
        ((uint64_t)desc->Format * 2654435761u) ^
        ((uint64_t)desc->Shader4ComponentMapping * 2246822519u) ^
        ((uint64_t)desc->ViewDimension * 3266489917u)) & (D3D12_SRV_CACHE_SLOTS - 1u);
}

static inline int rsx_d3d12_srv_match(const rsx_d3d12_cached_srv* entry,
    ID3D12Resource* resource, const D3D12_SHADER_RESOURCE_VIEW_DESC* desc)
{
    return entry->valid && entry->resource == resource &&
        memcmp(&entry->desc, desc, sizeof(*desc)) == 0;
}

/* Called only on an exact descriptor miss with no pinned conflicting source. */
static inline void rsx_d3d12_srv_cache_replace(rsx_d3d12_srv_cache* cache,
    ID3D12Device* device, unsigned index, D3D12_CPU_DESCRIPTOR_HANDLE source,
    ID3D12Resource* resource, const D3D12_SHADER_RESOURCE_VIEW_DESC* desc)
{
    rsx_d3d12_cached_srv* entry = &cache->entries[index];
    /* Retain the identity until reset so a released COM pointer cannot
     * be mistaken for a different resource allocated at the same address. */
    if (resource) resource->lpVtbl->AddRef(resource);
    if (entry->valid && entry->resource)
        entry->resource->lpVtbl->Release(entry->resource);
    if (cache->sparse_reset && !entry->valid)
        cache->occupied[cache->occupied_count++] = (uint16_t)index;
    device->lpVtbl->CreateShaderResourceView(device, resource, desc, source);
    entry->resource = resource;
    entry->desc = *desc;
    entry->valid = 1;
    cache->creates++;
}

static inline void rsx_d3d12_srv_cache_fill(rsx_d3d12_srv_cache* cache,
    ID3D12Device* device, unsigned index, D3D12_CPU_DESCRIPTOR_HANDLE source,
    ID3D12Resource* resource, const D3D12_SHADER_RESOURCE_VIEW_DESC* desc)
{
    if (!rsx_d3d12_srv_match(&cache->entries[index], resource, desc))
        rsx_d3d12_srv_cache_replace(cache, device, index, source, resource, desc);
    else cache->hits++;
}
static inline void rsx_d3d12_srv_cache_write(rsx_d3d12_srv_cache* cache,
    ID3D12Device* device, UINT increment, D3D12_CPU_DESCRIPTOR_HANDLE destination,
    ID3D12Resource* resource, const D3D12_SHADER_RESOURCE_VIEW_DESC* desc)
{
    if (!rsx_d3d12_srv_cache_prepare(cache, device)) {
        device->lpVtbl->CreateShaderResourceView(device, resource, desc, destination);
        cache->creates++;
        return;
    }
    const unsigned index = rsx_d3d12_srv_index(resource, desc);
    D3D12_CPU_DESCRIPTOR_HANDLE source;
    cache->heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(cache->heap, &source);
    source.ptr += (uint64_t)index * increment;
    rsx_d3d12_srv_cache_fill(cache, device, index, source, resource, desc);
    /* D3D12 descriptor-copy sources must be non-shader-visible. */
    device->lpVtbl->CopyDescriptorsSimple(device, 1, destination, source,
        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    cache->copies++;
}

/* Resolve all sources before one CopyDescriptors call. A direct-mapped
 * collision must not overwrite a source already selected in this batch.
 * Spill to its dedicated CPU-only slot instead. The caller retains every
 * request's resource through the call; normal GPU retirement is unchanged. */
static inline void rsx_d3d12_srv_cache_batch(rsx_d3d12_srv_cache* cache,
    ID3D12Device* device, UINT increment, D3D12_CPU_DESCRIPTOR_HANDLE destination,
    const rsx_d3d12_srv_request* requests, UINT count)
{
    if (!count) return;
    if (count > D3D12_SRV_BATCH_MAX || !rsx_d3d12_srv_cache_prepare(cache, device)) {
        for (UINT i = 0; i < count; ++i) {
            rsx_d3d12_srv_cache_write(cache, device, increment, destination,
                requests[i].resource, &requests[i].desc);
            destination.ptr += increment;
        }
        return;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE base, sources[D3D12_SRV_BATCH_MAX];
    cache->heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(cache->heap, &base);
    if (cache->batch_pinset) {
        /* A matching entry cannot overwrite a selected descriptor. On a miss
         * the bitset tells whether its CPU-only slot is already a source.
         * Spill slots are unique per request and never enter the bitset. */
        uint32_t pinned[D3D12_SRV_CACHE_SLOTS / 32u] = {0};
        for (UINT i = 0; i < count; ++i) {
            const rsx_d3d12_srv_request* req = &requests[i];
            const unsigned index = rsx_d3d12_srv_index(req->resource, &req->desc);
            const uint32_t bit = UINT32_C(1) << (index & 31u);
            uint32_t* word = &pinned[index >> 5];
            if (rsx_d3d12_srv_match(&cache->entries[index], req->resource, &req->desc)) {
                sources[i].ptr = base.ptr + (uint64_t)index * increment;
                ++cache->hits;
            } else if (*word & bit) {
                sources[i].ptr = base.ptr + (uint64_t)(D3D12_SRV_CACHE_SLOTS + i) * increment;
                device->lpVtbl->CreateShaderResourceView(device, req->resource, &req->desc, sources[i]);
                ++cache->creates;
                continue;
            } else {
                sources[i].ptr = base.ptr + (uint64_t)index * increment;
                rsx_d3d12_srv_cache_replace(cache, device, index, sources[i], req->resource, &req->desc);
            }
            *word |= bit;
        }
    } else {
        unsigned buckets[D3D12_SRV_BATCH_MAX];
        for (UINT i = 0; i < count; ++i) {
            const rsx_d3d12_srv_request* req = &requests[i];
            unsigned index = rsx_d3d12_srv_index(req->resource, &req->desc);
            int pinned = 0;
            for (UINT j = 0; j < i; ++j) if (buckets[j] == index) { pinned = 1; break; }
            if (pinned && !rsx_d3d12_srv_match(&cache->entries[index], req->resource, &req->desc)) {
                index = D3D12_SRV_CACHE_SLOTS + i;
                sources[i].ptr = base.ptr + (uint64_t)index * increment;
                device->lpVtbl->CreateShaderResourceView(device, req->resource, &req->desc, sources[i]);
                cache->creates++;
            } else {
                sources[i].ptr = base.ptr + (uint64_t)index * increment;
                rsx_d3d12_srv_cache_fill(cache, device, index, sources[i], req->resource, &req->desc);
            }
            buckets[i] = index;
        }
    }
    device->lpVtbl->CopyDescriptors(device, 1, &destination, &count,
        count, sources, NULL, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    cache->copies++; /* API calls, not descriptor count */
}
/* Submission-local exact table reuse. Entries retain resource identity while
 * indexed; the owning shader-visible descriptor table is immutable until the
 * submission slot retires. This is a bounded recent-table cache, not a
 * lifetime extension for GPU work (the backend owns normal GPU retirement). */
#define D3D12_SRV_TABLE_RECENT 4u
#define D3D12_SRV_TABLE_INDEX_SETS 16u
#define D3D12_SRV_TABLE_INDEX_SLOTS (D3D12_SRV_TABLE_INDEX_SETS * 2u)
typedef struct {
    rsx_d3d12_srv_request requests[D3D12_SRV_BATCH_MAX];
    uint32_t count, draw;
} rsx_d3d12_srv_table_entry;

typedef struct {
    rsx_d3d12_srv_table_entry entries[D3D12_SRV_TABLE_INDEX_SLOTS];
    unsigned next, last;
    uint8_t set_next[D3D12_SRV_TABLE_INDEX_SETS];
    int indexed;
} rsx_d3d12_srv_table_cache;

static inline void rsx_d3d12_srv_request_release(rsx_d3d12_srv_request* request)
{
    if (request->resource) request->resource->lpVtbl->Release(request->resource);
    request->resource = NULL;
}

static inline void rsx_d3d12_srv_table_entry_reset(rsx_d3d12_srv_table_entry* entry)
{
    for (unsigned i = 0; i < entry->count; ++i)
        rsx_d3d12_srv_request_release(&entry->requests[i]);
    entry->count = 0;
}

static inline void rsx_d3d12_srv_table_reset(rsx_d3d12_srv_table_cache* cache)
{
    const unsigned count = cache->indexed ? D3D12_SRV_TABLE_INDEX_SLOTS : D3D12_SRV_TABLE_RECENT;
    for (unsigned i = 0; i < count; ++i)
        rsx_d3d12_srv_table_entry_reset(&cache->entries[i]);
    cache->next = cache->last = 0;
    memset(cache->set_next, 0, sizeof(cache->set_next));
}

static inline void rsx_d3d12_srv_table_configure(rsx_d3d12_srv_table_cache* cache, int indexed)
{
    if (cache->indexed != !!indexed) {
        rsx_d3d12_srv_table_reset(cache);
        cache->indexed = !!indexed;
    }
}

/* Cheap ordered fingerprint; only a candidate selector. The complete
 * resource pointers and descriptor bytes remain the equality predicate. */
static inline unsigned rsx_d3d12_srv_table_set(const rsx_d3d12_srv_request* requests, unsigned count)
{
    uint32_t h = 2166136261u ^ count;
    for (unsigned i = 0; i < count; ++i) {
        const D3D12_SHADER_RESOURCE_VIEW_DESC* d = &requests[i].desc;
        uint32_t part = rsx_d3d12_srv_index(requests[i].resource, d);
        if (d->ViewDimension == D3D12_SRV_DIMENSION_TEXTURE2D)
            part ^= d->Texture2D.MipLevels * 0x9e3779b1u ^ d->Texture2D.MostDetailedMip;
        else if (d->ViewDimension == D3D12_SRV_DIMENSION_TEXTURECUBE)
            part ^= d->TextureCube.MipLevels * 0x9e3779b1u ^ d->TextureCube.MostDetailedMip;
        h = (h ^ part) * 16777619u;
    }
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    return h & (D3D12_SRV_TABLE_INDEX_SETS - 1u);
}

static inline int rsx_d3d12_srv_table_match(const rsx_d3d12_srv_table_entry* entry,
    const rsx_d3d12_srv_request* requests, unsigned count)
{
    if (!count || entry->count != count) return 0;
    for (unsigned i = 0; i < count; ++i)
        if (entry->requests[i].resource != requests[i].resource ||
            memcmp(&entry->requests[i].desc, &requests[i].desc,
                sizeof(requests[i].desc))) return 0;
    return 1;
}

static inline int rsx_d3d12_srv_table_lookup(rsx_d3d12_srv_table_cache* cache,
    const rsx_d3d12_srv_request* requests, unsigned count, uint32_t* draw)
{
    if (!count || count > D3D12_SRV_BATCH_MAX) return 0;
    if (cache->indexed) {
        unsigned i = cache->last;
        if (!rsx_d3d12_srv_table_match(&cache->entries[i], requests, count)) {
            const unsigned set = rsx_d3d12_srv_table_set(requests, count);
            i = set * 2u + (cache->set_next[set] ^ 1u);
            if (!rsx_d3d12_srv_table_match(&cache->entries[i], requests, count)) {
                i ^= 1u;
                if (!rsx_d3d12_srv_table_match(&cache->entries[i], requests, count)) return 0;
            }
        }
        cache->last = i;
        cache->set_next[i / 2u] = (uint8_t)((i & 1u) ^ 1u);
        *draw = cache->entries[i].draw;
        return 1;
    }
    /* Fast path: the last successful table. Then try non-adjacent tables. */
    for (unsigned probe = 0; probe < D3D12_SRV_TABLE_RECENT; ++probe) {
        const unsigned i = (cache->last + probe) % D3D12_SRV_TABLE_RECENT;
        if (rsx_d3d12_srv_table_match(&cache->entries[i], requests, count)) {
            cache->last = i;
            *draw = cache->entries[i].draw;
            return 1;
        }
    }
    return 0;
}

/* On a full-table miss, consume the caller's retained requests. Never store
 * partial descriptor tables. Eviction drops only CPU identity references. */
static inline void rsx_d3d12_srv_table_store(rsx_d3d12_srv_table_cache* cache,
    rsx_d3d12_srv_request* requests, unsigned count, uint32_t draw)
{
    if (!count || count > D3D12_SRV_BATCH_MAX) return;
    unsigned i = cache->next;
    if (cache->indexed) {
        const unsigned set = rsx_d3d12_srv_table_set(requests, count);
        const unsigned a = set * 2u, b = a + 1u;
        i = !cache->entries[a].count ? a : !cache->entries[b].count ? b : a + cache->set_next[set];
        cache->set_next[set] = (uint8_t)((i & 1u) ^ 1u);
    }
    rsx_d3d12_srv_table_entry* entry = &cache->entries[i];
    rsx_d3d12_srv_table_entry_reset(entry);
    for (unsigned j = 0; j < count; ++j) {
        entry->requests[j] = requests[j];
        requests[j].resource = NULL;
    }
    entry->count = count;
    entry->draw = draw;
    cache->last = i;
    if (!cache->indexed) cache->next = (i + 1u) % D3D12_SRV_TABLE_RECENT;
}
#endif
