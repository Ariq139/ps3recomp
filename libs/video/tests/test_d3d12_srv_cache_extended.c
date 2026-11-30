#include <windows.h>
#include <initguid.h>
#include "rsx_d3d12_srv_cache.h"
#include <assert.h>
#include <stdio.h>

static ID3D12Resource resources[4];
static ULONG refs[4];
static ID3D12Device device;
static rsx_d3d12_srv_cache descriptors;
static rsx_d3d12_srv_table_cache tables;
static unsigned creates;

static ULONG STDMETHODCALLTYPE addref(ID3D12Resource* resource)
{
    assert(resource >= resources && resource < resources + 4);
    return ++refs[resource - resources];
}
static ULONG STDMETHODCALLTYPE release(ID3D12Resource* resource)
{
    assert(resource >= resources && resource < resources + 4);
    assert(refs[resource - resources]);
    return --refs[resource - resources];
}
static void STDMETHODCALLTYPE create_view(ID3D12Device* dev, ID3D12Resource* resource,
    const D3D12_SHADER_RESOURCE_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE destination)
{
    (void)dev; (void)resource; (void)desc; (void)destination;
    ++creates;
}
static void check_empty(void)
{
    for (unsigned i = 0; i < 4; ++i) assert(!refs[i]);
}
static D3D12_SHADER_RESOURCE_VIEW_DESC make_desc(unsigned key)
{
    D3D12_SHADER_RESOURCE_VIEW_DESC d;
    memset(&d, 0, sizeof(d));
    d.Format = DXGI_FORMAT_R8_UNORM;
    d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    d.Texture2D.MipLevels = key + 1;
    return d;
}
static void test_resets(void)
{
    const D3D12_CPU_DESCRIPTOR_HANDLE handle = {0};
    for (int sparse = 0; sparse < 2; ++sparse) {
        rsx_d3d12_srv_cache_configure(&descriptors, sparse);
        const uint64_t before = descriptors.reset_slots;
        for (unsigned pass = 0; pass < 8; ++pass) {
            D3D12_SHADER_RESOURCE_VIEW_DESC d = make_desc(pass);
            /* Replacements, duplicate hits, and occupied null descriptors. */
            rsx_d3d12_srv_cache_fill(&descriptors, &device, 7, handle, &resources[0], &d);
            rsx_d3d12_srv_cache_fill(&descriptors, &device, 7, handle, &resources[0], &d);
            rsx_d3d12_srv_cache_fill(&descriptors, &device, 7, handle, &resources[1], &d);
            rsx_d3d12_srv_cache_fill(&descriptors, &device, 100, handle, NULL, &d);
            rsx_d3d12_srv_cache_fill(&descriptors, &device, 2047, handle, &resources[2], &d);
            assert(!refs[0] && refs[1] == 1 && refs[2] == 1);
            assert(descriptors.occupied_count == (sparse ? 3u : 0u));
            rsx_d3d12_srv_cache_reset(&descriptors);
            check_empty();
            assert(!descriptors.entries[7].valid && !descriptors.entries[100].valid && !descriptors.entries[2047].valid);
        }
        assert(descriptors.reset_slots - before == 8u * (sparse ? 3u : D3D12_SRV_CACHE_SLOTS));
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC d = make_desc(0);
    /* Fill every slot, then replace one: occupied list must not overflow. */
    for (unsigned i = 0; i < D3D12_SRV_CACHE_SLOTS; ++i)
        rsx_d3d12_srv_cache_fill(&descriptors, &device, i, handle, &resources[0], &d);
    rsx_d3d12_srv_cache_fill(&descriptors, &device, 42, handle, &resources[1], &d);
    assert(descriptors.occupied_count == D3D12_SRV_CACHE_SLOTS);
    assert(refs[0] == D3D12_SRV_CACHE_SLOTS - 1 && refs[1] == 1);
    rsx_d3d12_srv_cache_configure(&descriptors, 0);
    check_empty();
    assert(!descriptors.entries[42].valid && !descriptors.occupied_count);
}

static void make_requests(rsx_d3d12_srv_request* pending, unsigned key, int retain)
{
    memset(pending, 0, D3D12_SRV_BATCH_MAX * sizeof(*pending));
    for (unsigned i = 0; i < D3D12_SRV_BATCH_MAX; ++i) {
        pending[i].resource = i % 5u == 0 ? NULL : &resources[(key + i) & 3u];
        pending[i].desc = make_desc(key * 3u + i);
        if (retain && pending[i].resource) addref(pending[i].resource);
    }
}
static void drop_pending(rsx_d3d12_srv_request* pending)
{
    for (unsigned i = 0; i < D3D12_SRV_BATCH_MAX; ++i)
        rsx_d3d12_srv_request_release(&pending[i]);
}
static uint32_t rng = 0x5ea95c13u;
static uint32_t rnd(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}
static unsigned test_tables(void)
{
    unsigned comparisons = 0;
    rsx_d3d12_srv_request pending[D3D12_SRV_BATCH_MAX];
    for (int indexed = 0; indexed <= 1; ++indexed) {
        rsx_d3d12_srv_table_configure(&tables, indexed);
        for (unsigned n = 0; n < 20000; ++n) {
            if (n % 129u == 0) { rsx_d3d12_srv_table_reset(&tables); check_empty(); }
            unsigned key = rnd() % 48u;
            make_requests(pending, key, 1);
            uint32_t owner = UINT32_MAX;
            int expected = 0;
            uint32_t expected_owner = UINT32_MAX;
            /* Linear oracle over resident entries, independent of indexing. */
            for (unsigned i = 0; i < (indexed ? D3D12_SRV_TABLE_INDEX_SLOTS : D3D12_SRV_TABLE_RECENT); ++i)
                if (rsx_d3d12_srv_table_match(&tables.entries[i], pending, D3D12_SRV_BATCH_MAX)) {
                    expected = 1; expected_owner = tables.entries[i].draw; break;
                }
            const int got = rsx_d3d12_srv_table_lookup(&tables, pending, D3D12_SRV_BATCH_MAX, &owner);
            assert(got == expected);
            if (got) {
                assert(owner == expected_owner);
                drop_pending(pending);
            } else {
                rsx_d3d12_srv_table_store(&tables, pending, D3D12_SRV_BATCH_MAX, n);
                for (unsigned i = 0; i < D3D12_SRV_BATCH_MAX; ++i) assert(!pending[i].resource);
            }
            ++comparisons;
            /* Compare all retained COM references to the live entry set. */
            ULONG live[4] = {0};
            for (unsigned i = 0; i < D3D12_SRV_TABLE_INDEX_SLOTS; ++i)
                for (unsigned j = 0; j < tables.entries[i].count; ++j) {
                    ID3D12Resource* resource = tables.entries[i].requests[j].resource;
                    if (resource) ++live[resource - resources];
                }
            for (unsigned i = 0; i < 4; ++i) assert(refs[i] == live[i]);
        }
        rsx_d3d12_srv_table_reset(&tables);
        check_empty();
    }
    /* Force three distinct tables into one indexed set. A/B/A/C evicts B. */
    unsigned keys[3], found = 0;
    for (unsigned k = 0; found < 3 && k < 1024; ++k) {
        make_requests(pending, k, 0);
        if (rsx_d3d12_srv_table_set(pending, D3D12_SRV_BATCH_MAX) == 0) keys[found++] = k;
    }
    assert(found == 3);
    for (unsigned i = 0; i < 2; ++i) {
        make_requests(pending, keys[i], 1);
        rsx_d3d12_srv_table_store(&tables, pending, D3D12_SRV_BATCH_MAX, i);
    }
    uint32_t owner;
    make_requests(pending, keys[0], 1);
    assert(rsx_d3d12_srv_table_lookup(&tables, pending, D3D12_SRV_BATCH_MAX, &owner) && owner == 0);
    drop_pending(pending);
    make_requests(pending, keys[2], 1);
    rsx_d3d12_srv_table_store(&tables, pending, D3D12_SRV_BATCH_MAX, 2);
    make_requests(pending, keys[1], 1);
    assert(!rsx_d3d12_srv_table_lookup(&tables, pending, D3D12_SRV_BATCH_MAX, &owner));
    drop_pending(pending);
    make_requests(pending, keys[0], 1);
    assert(rsx_d3d12_srv_table_lookup(&tables, pending, D3D12_SRV_BATCH_MAX, &owner) && owner == 0);
    drop_pending(pending);
    rsx_d3d12_srv_table_configure(&tables, 0);
    check_empty();
    return comparisons;
}
int main(void)
{
    static ID3D12ResourceVtbl rv = {.AddRef = addref, .Release = release};
    static ID3D12DeviceVtbl dv = {.CreateShaderResourceView = create_view};
    device.lpVtbl = &dv;
    for (unsigned i = 0; i < 4; ++i) resources[i].lpVtbl = &rv;
    test_resets();
    const unsigned n = test_tables();
    printf("SRV extended: %u exact table comparisons, reference balance and occupied reset passed\n", n);
    return 0;
}
