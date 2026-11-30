#include <windows.h>
#include <initguid.h>
#include "rsx_d3d12_srv_cache.h"
#include <assert.h>
#include <stdio.h>

static ID3D12Resource resources[32];
static ULONG refs[32];
static ID3D12Device device;
static ID3D12DescriptorHeap heap;
static rsx_d3d12_srv_cache cache;
static rsx_d3d12_srv_request cpu[D3D12_SRV_HEAP_SLOTS], gpu[32];
static unsigned creates, copies;
static uint32_t rng;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static ULONG STDMETHODCALLTYPE addref(ID3D12Resource* r)
{ assert(r >= resources && r < resources + 32); return ++refs[r - resources]; }
static ULONG STDMETHODCALLTYPE release(ID3D12Resource* r)
{ assert(r >= resources && r < resources + 32 && refs[r - resources]); return --refs[r - resources]; }
static D3D12_CPU_DESCRIPTOR_HANDLE* STDMETHODCALLTYPE heap_start(ID3D12DescriptorHeap* h,
    D3D12_CPU_DESCRIPTOR_HANDLE* handle)
{ assert(h == &heap); handle->ptr = 0x10000u; return handle; }
static void STDMETHODCALLTYPE create_view(ID3D12Device* d, ID3D12Resource* r,
    const D3D12_SHADER_RESOURCE_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE out)
{
    (void)d;
    assert(out.ptr >= 0x10000u);
    rsx_d3d12_srv_request* dst;
    if (out.ptr < 0x100000u) {
        const size_t slot = (out.ptr - 0x10000u) / 32u;
        assert(slot < D3D12_SRV_HEAP_SLOTS); dst = &cpu[slot];
    } else {
        const size_t slot = (out.ptr - 0x100000u) / 32u;
        assert(slot < 32u); dst = &gpu[slot];
    }
    dst->resource = r;
    memcpy(&dst->desc, desc, sizeof(*desc));
    ++creates;
}
static void STDMETHODCALLTYPE copy_one(ID3D12Device* d, UINT count,
    D3D12_CPU_DESCRIPTOR_HANDLE dst, D3D12_CPU_DESCRIPTOR_HANDLE src, D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    (void)d; (void)type;
    assert(count == 1 && dst.ptr >= 0x100000u && src.ptr >= 0x10000u && src.ptr < 0x100000u);
    const size_t a = (dst.ptr - 0x100000u) / 32u, b = (src.ptr - 0x10000u) / 32u;
    assert(a < 32u && b < D3D12_SRV_HEAP_SLOTS);
    gpu[a] = cpu[b];
    ++copies;
}
static void STDMETHODCALLTYPE copy_batch(ID3D12Device* d, UINT nd,
    const D3D12_CPU_DESCRIPTOR_HANDLE* dst, const UINT* ds, UINT ns,
    const D3D12_CPU_DESCRIPTOR_HANDLE* src, const UINT* ss, D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    assert(nd == 1 && ds[0] == ns && !ss);
    for (UINT i = 0; i < ns; ++i) {
        const D3D12_CPU_DESCRIPTOR_HANDLE out = {dst[0].ptr + i * 32u};
        copy_one(d, 1, out, src[i], type);
    }
}

typedef struct { uint64_t creates, hits, copies, checksum, spills; } result;
static result run(int pinset, int sparse)
{
    memset(&cache, 0, sizeof(cache));
    memset(refs, 0, sizeof(refs));
    memset(cpu, 0, sizeof(cpu));
    memset(gpu, 0, sizeof(gpu));
    creates = copies = 0;
    cache.heap = &heap; cache.attempted = 1;
    cache.batch_pinset = pinset;
    rsx_d3d12_srv_cache_configure(&cache, sparse);
    rng = 0x8274af61u;
    uint64_t checksum = 0;
    unsigned total = 0;
    for (unsigned n = 0; n < 16000; ++n) {
        if (!(n % 113u)) rsx_d3d12_srv_cache_reset(&cache);
        const unsigned count = n % 31u == 0 ? 24u : 1u + rnd() % 20u;
        rsx_d3d12_srv_request requests[32] = {0};
        for (unsigned i = 0; i < count; ++i) {
            const unsigned resource = n % 3u == 0 ? 0u : rnd() % 33u;
            requests[i].resource = resource == 32 ? NULL : &resources[resource];
            D3D12_SHADER_RESOURCE_VIEW_DESC* desc = &requests[i].desc;
            desc->Format = DXGI_FORMAT_R8_UNORM;
            desc->ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            desc->Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc->Texture2D.MipLevels = 1u + rnd() % 4u;
            if (i && (rnd() & 3u) == 0) requests[i] = requests[i - 1u];
        }
        const D3D12_CPU_DESCRIPTOR_HANDLE destination = {0x100000u};
        rsx_d3d12_srv_cache_batch(&cache, &device, 32, destination, requests, count);
        for (unsigned i = 0; i < count; ++i) {
            assert(gpu[i].resource == requests[i].resource);
            assert(!memcmp(&gpu[i].desc, &requests[i].desc, sizeof(gpu[i].desc)));
            checksum = checksum * UINT64_C(1099511628211) + gpu[i].desc.Texture2D.MipLevels;
        }
        total += count;
        ULONG expected[32] = {0};
        for (unsigned i = 0; i < D3D12_SRV_CACHE_SLOTS; ++i)
            if (cache.entries[i].valid && cache.entries[i].resource)
                ++expected[cache.entries[i].resource - resources];
        for (unsigned i = 0; i < 32; ++i) assert(expected[i] == refs[i]);
    }
    unsigned spills = 0;
    for (unsigned i = D3D12_SRV_CACHE_SLOTS; i < D3D12_SRV_HEAP_SLOTS; ++i)
        spills += cpu[i].desc.Texture2D.MipLevels != 0;
    assert(spills > 0 && creates == cache.creates && copies == total);
    rsx_d3d12_srv_cache_reset(&cache);
    for (unsigned i = 0; i < 32; ++i) assert(!refs[i]);
    printf("pinset=%d sparse=%d: %u descriptors, %llu creates, %llu hits, %llu copies\n",
        pinset, sparse, total, (unsigned long long)cache.creates,
        (unsigned long long)cache.hits, (unsigned long long)cache.copies);
    return (result){cache.creates, cache.hits, cache.copies, checksum, spills};
}

int main(void)
{
    static ID3D12ResourceVtbl rv = {.AddRef = addref, .Release = release};
    static ID3D12DescriptorHeapVtbl hv = {.GetCPUDescriptorHandleForHeapStart = heap_start};
    static ID3D12DeviceVtbl dv = {.CreateShaderResourceView = create_view,
        .CopyDescriptorsSimple = copy_one, .CopyDescriptors = copy_batch};
    device.lpVtbl = &dv; heap.lpVtbl = &hv;
    for (unsigned i = 0; i < 32; ++i) resources[i].lpVtbl = &rv;
    for (int sparse = 0; sparse < 2; ++sparse) {
        result a = run(0, sparse), b = run(1, sparse);
        assert(a.creates == b.creates && a.hits == b.hits && a.copies == b.copies &&
            a.checksum == b.checksum && a.spills == b.spills);
    }
    puts("SRV batch pinset: descriptor output, spill decisions, counts and reference balance passed");
    return 0;
}
