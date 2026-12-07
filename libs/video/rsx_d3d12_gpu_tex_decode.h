/* Experimental swizzled 32-bit texture decode. Raw upload SRV -> pitched
 * default-heap UAV -> ordinary CopyTextureRegion. The CPU decoder remains
 * authoritative for unsupported formats and all failed preflight attempts.
 * Included by rsx_d3d12_backend.c after the device and retirement helpers. */
#ifndef RSX_D3D12_GPU_TEX_DECODE_H
#define RSX_D3D12_GPU_TEX_DECODE_H

static ID3D12RootSignature* s_decode_root;
static ID3D12PipelineState* s_decode_pso;
static ID3D12Resource* s_decode_scratch[FRAME_COUNT];
static u64 s_decode_capacity[FRAME_COUNT];
static int s_decode_attempted;

static const char s_decode_hlsl[] =
    "ByteAddressBuffer inputBytes : register(t0);\n"
    "RWByteAddressBuffer outputBytes : register(u0);\n"
    "cbuffer Params : register(b0) { uint width, height, pitch, logw, logh, flags; };\n"
    "[numthreads(8,8,1)] void main(uint3 id : SV_DispatchThreadID) {\n"
    " if (id.x >= width || id.y >= height) return;\n"
    " uint x=id.x,y=id.y,lw=logw,lh=logh,off=0,shift=0;\n"
    " while(lw && lh) { off|=(x&1u)<<shift++; x>>=1; off|=(y&1u)<<shift++; y>>=1; --lw; --lh; }\n"
    " off|=(x|y)<<shift;\n"
    " uint v=inputBytes.Load(off*4u);\n"
    " if((flags&1u)==0u) v=(v>>8)|(v<<24);\n"
    " if(flags&2u) v|=0xff000000u;\n"
    " outputBytes.Store(id.y*pitch+id.x*4u,v);\n"
    "}\n";

static int d3d12_decode_init(void)
{
    if (s_decode_attempted) return s_decode_pso != NULL;
    s_decode_attempted = 1;
    D3D12_ROOT_PARAMETER p[3] = {0};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    p[0].Descriptor.ShaderRegister = 0;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    p[1].Descriptor.ShaderRegister = 0;
    p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p[2].Constants.ShaderRegister = 0;
    p[2].Constants.Num32BitValues = 6;
    D3D12_ROOT_SIGNATURE_DESC rd = {0};
    rd.NumParameters = 3; rd.pParameters = p;
    ID3DBlob *sig = NULL, *err = NULL, *shader = NULL;
    HRESULT hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (err) { err->lpVtbl->Release(err); err = NULL; }
    if (SUCCEEDED(hr) && sig)
        hr = s_d3d.device->lpVtbl->CreateRootSignature(s_d3d.device, 0,
            sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
            &IID_ID3D12RootSignature, (void**)&s_decode_root);
    if (sig) sig->lpVtbl->Release(sig);
    if (FAILED(hr) || !s_decode_root) return 0;
    hr = d3d12_compile_cached(s_decode_hlsl, sizeof(s_decode_hlsl)-1,
        "rsx_gpu_tex_decode", NULL, NULL, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0, &shader, &err);
    if (err) err->lpVtbl->Release(err);
    if (SUCCEEDED(hr) && shader) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {0};
        pd.pRootSignature = s_decode_root;
        pd.CS.pShaderBytecode = shader->lpVtbl->GetBufferPointer(shader);
        pd.CS.BytecodeLength = shader->lpVtbl->GetBufferSize(shader);
        hr = s_d3d.device->lpVtbl->CreateComputePipelineState(s_d3d.device, &pd,
            &IID_ID3D12PipelineState, (void**)&s_decode_pso);
    }
    if (shader) shader->lpVtbl->Release(shader);
    return SUCCEEDED(hr) && s_decode_pso != NULL;
}

static int d3d12_decode_prepare(u32 slot, u64 bytes)
{
    if (!d3d12_decode_init()) return 0;
    if (s_decode_scratch[slot] && s_decode_capacity[slot] >= bytes) return 1;
    if (!d3d12_retire_resource(&s_decode_scratch[slot])) return 0;
    s_decode_capacity[slot] = 0;
    D3D12_HEAP_PROPERTIES hp = {0}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC d = {0};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = bytes; d.Height = 1; d.DepthOrArraySize = 1;
    d.MipLevels = 1; d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    HRESULT hr = s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device,
        &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_SOURCE,
        NULL, &IID_ID3D12Resource, (void**)&s_decode_scratch[slot]);
    if (FAILED(hr)) return 0;
    s_decode_capacity[slot] = bytes;
    return 1;
}

static void d3d12_decode_record(u32 slot, ID3D12Resource* source, u64 source_offset, u32 w, u32 h,
                                u32 pitch, u32 basef)
{
    ID3D12GraphicsCommandList* cl = s_d3d.cmd_list;
    ID3D12Resource* scratch = s_decode_scratch[slot];
    D3D12_RESOURCE_BARRIER b = {0};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = scratch;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    cl->lpVtbl->ResourceBarrier(cl, 1, &b);
    cl->lpVtbl->SetComputeRootSignature(cl, s_decode_root);
    cl->lpVtbl->SetPipelineState(cl, s_decode_pso);
    cl->lpVtbl->SetComputeRootShaderResourceView(cl, 0, source->lpVtbl->GetGPUVirtualAddress(source)+source_offset);
    cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 1, scratch->lpVtbl->GetGPUVirtualAddress(scratch));
    u32 params[6] = {w,h,pitch,rsx_log2_ceil(w),rsx_log2_ceil(h),
        (rsx_texture_argb_is_rgba() ? 1u : 0u) | (basef == 0x9Eu ? 2u : 0u)};
    cl->lpVtbl->SetComputeRoot32BitConstants(cl, 2, 6, params, 0);
    cl->lpVtbl->Dispatch(cl, (w+7u)/8u, (h+7u)/8u, 1);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    cl->lpVtbl->ResourceBarrier(cl, 1, &b);
}

static void d3d12_decode_destroy(void)
{
    for (u32 i=0; i<FRAME_COUNT; ++i) {
        if (s_decode_scratch[i]) s_decode_scratch[i]->lpVtbl->Release(s_decode_scratch[i]);
        s_decode_scratch[i]=NULL; s_decode_capacity[i]=0;
    }
    if (s_decode_pso) s_decode_pso->lpVtbl->Release(s_decode_pso);
    if (s_decode_root) s_decode_root->lpVtbl->Release(s_decode_root);
    s_decode_pso=NULL; s_decode_root=NULL; s_decode_attempted=0;
}
#endif
