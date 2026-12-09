/* Included by the D3D12 backend after its state definition. XRD664 only.
 * The render thread owns every renderer object; the display worker owns its
 * independent DIRECT queue, allocator, list, fence and swapchain buffers.
 * A one-packet mailbox has no drops. Offscreen scanout targets cross queues
 * only in COMMON state, with explicit GPU waits in both directions. */
#ifndef RSX_D3D12_ASYNC_PRESENT_H
#define RSX_D3D12_ASYNC_PRESENT_H
static void d3d12_sync_stop(const char*,u64,HRESULT);
typedef struct {
    int active;
    volatile LONG stop;
    HANDLE thread,request,done,copy_event,kick;
    ID3D12CommandQueue* queue;
    ID3D12CommandAllocator* allocator;
    ID3D12GraphicsCommandList* list;
    ID3D12Fence* fence;
    ID3D12Resource* swap[FRAME_COUNT];
    ID3D12Resource* stage[FRAME_COUNT];
    u64 copy_serial,stage_retire[FRAME_COUNT],ready_fence;
    u32 packet;
} D3D12AsyncPresent;
static D3D12AsyncPresent s_async_present;
static int s_async_present_requested,s_async_return_allowed;
static HANDLE s_async_present_kick;

static void d3d12_async_release(void)
{
    D3D12AsyncPresent* p=&s_async_present;
    for(unsigned i=0;i<FRAME_COUNT;i++){
        if(p->swap[i])p->swap[i]->lpVtbl->Release(p->swap[i]);
        if(p->stage[i])p->stage[i]->lpVtbl->Release(p->stage[i]);
    }
    if(p->list)p->list->lpVtbl->Release(p->list);
    if(p->allocator)p->allocator->lpVtbl->Release(p->allocator);
    if(p->fence)p->fence->lpVtbl->Release(p->fence);
    if(p->queue)p->queue->lpVtbl->Release(p->queue);
    if(p->request)CloseHandle(p->request);
    if(p->done)CloseHandle(p->done);
    if(p->copy_event)CloseHandle(p->copy_event);
    memset(p,0,sizeof(*p));
}
static int d3d12_async_prepare(u32 width,u32 height)
{
    if(!s_async_present_requested)return 0;
    D3D12AsyncPresent* p=&s_async_present;
    D3D12_COMMAND_QUEUE_DESC q={0};q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    D3D12_HEAP_PROPERTIES hp={0};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
    hp.CreationNodeMask=hp.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC td={0};
    td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width=width;td.Height=height;td.DepthOrArraySize=1;td.MipLevels=1;
    td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;td.SampleDesc.Count=1;
    td.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;td.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ID3D12Device* d=s_d3d.device;
    if(FAILED(d->lpVtbl->CreateCommandQueue(d,&q,&IID_ID3D12CommandQueue,(void**)&p->queue)))goto fail;
    if(FAILED(d->lpVtbl->CreateCommandAllocator(d,D3D12_COMMAND_LIST_TYPE_DIRECT,
               &IID_ID3D12CommandAllocator,(void**)&p->allocator)))goto fail;
    if(FAILED(d->lpVtbl->CreateCommandList(d,0,D3D12_COMMAND_LIST_TYPE_DIRECT,p->allocator,NULL,
               &IID_ID3D12GraphicsCommandList,(void**)&p->list)))goto fail;
    if(FAILED(p->list->lpVtbl->Close(p->list)))goto fail;
    if(FAILED(d->lpVtbl->CreateFence(d,0,D3D12_FENCE_FLAG_NONE,&IID_ID3D12Fence,(void**)&p->fence)))goto fail;
    for(unsigned i=0;i<FRAME_COUNT;i++)
        if(FAILED(d->lpVtbl->CreateCommittedResource(d,&hp,D3D12_HEAP_FLAG_NONE,&td,
                  D3D12_RESOURCE_STATE_COMMON,NULL,&IID_ID3D12Resource,(void**)&p->stage[i])))goto fail;
    p->request=CreateEvent(NULL,FALSE,FALSE,NULL);
    p->done=CreateEvent(NULL,TRUE,TRUE,NULL);
    p->copy_event=CreateEvent(NULL,FALSE,FALSE,NULL);
    if(!p->request||!p->done||!p->copy_event)goto fail;
    p->kick=s_async_present_kick;
    p->active=1;
    return 1;
fail:
    d3d12_async_release();
    fprintf(stderr,"[d3d12 async] setup unavailable; using original swapchain targets\n");
    return 0;
}
static void d3d12_async_check(HRESULT hr,const char* what,u64 serial)
{
    if(FAILED(hr))d3d12_sync_stop(what,serial,hr);
}
static void d3d12_async_wait_copy(u64 serial)
{
    D3D12AsyncPresent* p=&s_async_present;
    if(!serial)return;
    u64 done=p->fence->lpVtbl->GetCompletedValue(p->fence);
    if(done==~(u64)0)d3d12_sync_stop("async display device lost",serial,DXGI_ERROR_DEVICE_REMOVED);
    if(done>=serial)return;
    d3d12_async_check(p->fence->lpVtbl->SetEventOnCompletion(p->fence,serial,p->copy_event),
                       "async display fence event",serial);
    for(;;){
        DWORD result=WaitForSingleObject(p->copy_event,2000);
        if(result!=WAIT_OBJECT_0&&result!=WAIT_TIMEOUT)
            d3d12_sync_stop("async display fence wait",serial,E_FAIL);
        done=p->fence->lpVtbl->GetCompletedValue(p->fence);
        if(done==~(u64)0)d3d12_sync_stop("async display device lost",serial,DXGI_ERROR_DEVICE_REMOVED);
        if(done>=serial)return;
        d3d12_async_check(s_d3d.device->lpVtbl->GetDeviceRemovedReason(s_d3d.device),
                          "async display device status",serial);
    }
}
static void d3d12_async_show(void)
{
    D3D12AsyncPresent* p=&s_async_present;
    const u32 src=p->packet;
    d3d12_async_wait_copy(p->copy_serial);
    const u32 dst=s_d3d.swap_chain->lpVtbl->GetCurrentBackBufferIndex(s_d3d.swap_chain);
    if(src>=FRAME_COUNT||dst>=FRAME_COUNT)d3d12_sync_stop("async display slot",p->ready_fence,E_FAIL);
    /* Producer's render fence covers all writes to the immutable source. */
    d3d12_async_check(p->queue->lpVtbl->Wait(p->queue,s_d3d.fence,p->ready_fence),"async display queue wait",p->ready_fence);
    d3d12_async_check(p->allocator->lpVtbl->Reset(p->allocator),"async display allocator",p->copy_serial);
    d3d12_async_check(p->list->lpVtbl->Reset(p->list,p->allocator,NULL),"async display list",p->copy_serial);
    D3D12_RESOURCE_BARRIER bar[2]={0};
    for(unsigned i=0;i<2;i++){
        bar[i].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        bar[i].Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        bar[i].Transition.StateBefore=D3D12_RESOURCE_STATE_COMMON;
    }
    bar[0].Transition.pResource=p->stage[src];bar[0].Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
    bar[1].Transition.pResource=p->swap[dst];bar[1].Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_DEST;
    p->list->lpVtbl->ResourceBarrier(p->list,2,bar);
    p->list->lpVtbl->CopyResource(p->list,p->swap[dst],p->stage[src]);
    for(unsigned i=0;i<2;i++){
        bar[i].Transition.StateBefore=bar[i].Transition.StateAfter;
        bar[i].Transition.StateAfter=D3D12_RESOURCE_STATE_COMMON;
    }
    p->list->lpVtbl->ResourceBarrier(p->list,2,bar);
    d3d12_async_check(p->list->lpVtbl->Close(p->list),"async display close",p->copy_serial);
    ID3D12CommandList* lists[]={(ID3D12CommandList*)p->list};
    p->queue->lpVtbl->ExecuteCommandLists(p->queue,1,lists);
    u64 serial=++p->copy_serial;
    d3d12_async_check(p->queue->lpVtbl->Signal(p->queue,p->fence,serial),"async display signal",serial);
    p->stage_retire[src]=serial;
    const uint64_t t0=PS3_FT_ON()?ps3_ft_now():0;
    HRESULT hr=s_d3d.swap_chain->lpVtbl->Present(s_d3d.swap_chain,1,0);
    if(t0){const uint64_t t=ps3_ft_now();const uint32_t tid=ps3_ft_host_tid();
        ps3_ft_span(PS3_FT_PRESENT,tid,0,0,t0,t);
        ps3_ft_span(PS3_FT_D3D12_PRESENT_RESULT,tid,(u32)hr,dst,t,t);}
    d3d12_async_check(hr,"async Present",serial);
}
static DWORD WINAPI d3d12_async_main(LPVOID unused)
{
    (void)unused;
    D3D12AsyncPresent* p=&s_async_present;
    ps3_host_sched_apply("PRESENT",-1);
    for(;;){
        if(WaitForSingleObject(p->request,INFINITE)!=WAIT_OBJECT_0)
            d3d12_sync_stop("async display request",0,E_FAIL);
        if(InterlockedCompareExchange(&p->stop,0,0))break;
        d3d12_async_show();
        if(!SetEvent(p->done))d3d12_sync_stop("async display completion",0,E_FAIL);
        if(p->kick)SetEvent(p->kick);
    }
    return 0;
}
static void d3d12_async_start(void)
{
    if(!s_async_present.active)return;
    s_async_present.thread=CreateThread(NULL,0,d3d12_async_main,NULL,0,NULL);
    fprintf(stderr,"[d3d12 async] independent scanout queue, %s; one outstanding present\n",
            s_async_present.thread?"display worker":"synchronous worker fallback");
}
static int d3d12_async_pending(void)
{
    D3D12AsyncPresent* p=&s_async_present;
    if(!p->active)return 0;
    DWORD r=WaitForSingleObject(p->done,0);
    if(r==WAIT_TIMEOUT)return 1;
    if(r!=WAIT_OBJECT_0)d3d12_sync_stop("async display poll",0,E_FAIL);
    return 0;
}
/* DXGI may send window-thread messages while inside Present. Dispatch them
 * while waiting, without calling backend shutdown recursively. WM_CLOSE
 * defers actual window destruction until the worker has joined. */
static void d3d12_async_wait_cpu(void)
{
    D3D12AsyncPresent* p=&s_async_present;
    while(d3d12_async_pending()){
        DWORD r=MsgWaitForMultipleObjectsEx(1,&p->done,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(r==WAIT_OBJECT_0)break;
        if(r!=WAIT_OBJECT_0+1)d3d12_sync_stop("async display wait",0,E_FAIL);
        MSG msg;
        while(PeekMessageA(&msg,NULL,0,0,PM_REMOVE)){
            if(msg.message==WM_QUIT){s_d3d.window_closed=1;continue;}
            TranslateMessage(&msg);DispatchMessageA(&msg);
        }
    }
}
static void d3d12_async_submit(u32 src,u64 ready)
{
    D3D12AsyncPresent* p=&s_async_present;
    d3d12_async_wait_cpu();
    p->packet=src;p->ready_fence=ready;
    if(!ResetEvent(p->done))d3d12_sync_stop("async display reset",ready,E_FAIL);
    if(p->thread){
        if(!SetEvent(p->request))d3d12_sync_stop("async display submit",ready,E_FAIL);
    }else{
        d3d12_async_show();
        if(!SetEvent(p->done))d3d12_sync_stop("async display completion",ready,E_FAIL);
    }
}
static void d3d12_async_reuse(u32 slot)
{
    /* One packet in flight, and the owner always rotates to a distinct
     * target. That slot's last display serial was published by a PREVIOUS
     * completed mailbox transaction. The GPU wait precedes every later write. */
    D3D12AsyncPresent* p=&s_async_present;
    const u64 retire=p->stage_retire[slot];
    if(retire)d3d12_async_check(s_d3d.cmd_queue->lpVtbl->Wait(s_d3d.cmd_queue,p->fence,retire),
                               "async scanout source reuse",retire);
}
static void d3d12_async_stop(void)
{
    D3D12AsyncPresent* p=&s_async_present;
    if(!p->active)return;
    d3d12_async_wait_cpu();
    if(p->thread){
        InterlockedExchange(&p->stop,1);
        if(!SetEvent(p->request)||WaitForSingleObject(p->thread,INFINITE)!=WAIT_OBJECT_0)
            d3d12_sync_stop("async display shutdown",0,E_FAIL);
        CloseHandle(p->thread);p->thread=NULL;
    }
    d3d12_async_wait_copy(p->copy_serial);
}
#endif
