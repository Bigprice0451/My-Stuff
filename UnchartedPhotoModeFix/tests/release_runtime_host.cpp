// Loads the actual drop-in ReShade and both add-ons in an isolated, hidden
// D3D12 host. The host is deliberately not named tll.exe: native game hooks
// must stay inactive. This verifies loading/ABI, not gameplay or visual quality.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>

using Microsoft::WRL::ComPtr;
static void require(bool ok,const char *what)
{if(!ok){std::fprintf(stderr,"FAIL: %s (last error %lu)\n",what,GetLastError());std::exit(1);}}
static void checked(HRESULT result,const char *what)
{if(FAILED(result)){std::fprintf(stderr,"FAIL: %s (HRESULT %08lx)\n",what,static_cast<unsigned long>(result));std::exit(1);}}

int main()
{
    wchar_t executable[32768]{},runtime[32768]{};
    require(GetModuleFileNameW(nullptr,executable,32768)>0,"host path");
    const auto reshade=GetModuleHandleW(L"dxgi.dll");
    require(reshade&&GetModuleFileNameW(reshade,runtime,32768)>0,"runtime loaded");
    require(std::filesystem::path(executable).parent_path()==std::filesystem::path(runtime).parent_path(),"local runtime selected");
    require(GetProcAddress(reshade,"ReShadeRegisterAddon")!=nullptr,"full add-on API present");
    HWND window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Chloe package fixture",
        WS_POPUP,0,0,128,128,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(window!=nullptr,"hidden window");
    ComPtr<IDXGIFactory4> factory;checked(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"factory");
    ComPtr<IDXGIAdapter> adapter;checked(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)),"software adapter");
    ComPtr<ID3D12Device> device;checked(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"D3D12 device");
    D3D12_COMMAND_QUEUE_DESC queue_description{};
    ComPtr<ID3D12CommandQueue> queue;checked(device->CreateCommandQueue(&queue_description,IID_PPV_ARGS(&queue)),"queue");
    DXGI_SWAP_CHAIN_DESC1 description{};description.Width=128;description.Height=128;
    description.Format=DXGI_FORMAT_R8G8B8A8_UNORM;description.SampleDesc.Count=1;
    description.BufferCount=2;description.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> base;checked(factory->CreateSwapChainForHwnd(queue.Get(),window,&description,nullptr,nullptr,&base),"swapchain");
    ComPtr<IDXGISwapChain3> swapchain;checked(base.As(&swapchain),"swapchain interface");
    ComPtr<ID3D12DescriptorHeap> heap;D3D12_DESCRIPTOR_HEAP_DESC heap_description{};
    heap_description.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap_description.NumDescriptors=2;
    checked(device->CreateDescriptorHeap(&heap_description,IID_PPV_ARGS(&heap)),"RTV heap");
    const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto first=heap->GetCPUDescriptorHandleForHeapStart();
    ComPtr<ID3D12Resource> buffers[2];
    for(unsigned i=0;i<2;++i){checked(swapchain->GetBuffer(i,IID_PPV_ARGS(&buffers[i])),"back buffer");
        auto handle=first;handle.ptr+=i*stride;device->CreateRenderTargetView(buffers[i].Get(),nullptr,handle);}
    ComPtr<ID3D12CommandAllocator> allocator;checked(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"allocator");
    ComPtr<ID3D12GraphicsCommandList> list;checked(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"list");
    checked(list->Close(),"initial close");
    ComPtr<ID3D12Fence> fence;checked(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"fence");
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);require(event!=nullptr,"fence event");
    // Actual native creation callbacks must report these depth allocations;
    // no draw, GPU readback or real game is involved.
    ComPtr<ID3D12Resource> depth;
    const auto create_depth=[&](unsigned edge) {
        D3D12_HEAP_PROPERTIES properties{};properties.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=edge;desc.Height=edge;desc.DepthOrArraySize=1;desc.MipLevels=1;
        desc.Format=DXGI_FORMAT_D32_FLOAT;desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        checked(device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,nullptr,IID_PPV_ARGS(&depth)),"depth resource");
    };
    create_depth(256);
    for(unsigned frame=0;frame<12;++frame)
    {
        if(frame==5){depth.Reset();create_depth(512);}
        checked(allocator->Reset(),"reset allocator");checked(list->Reset(allocator.Get(),nullptr),"reset list");
        const auto index=swapchain->GetCurrentBackBufferIndex();auto handle=first;handle.ptr+=index*stride;
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource=buffers[index].Get();barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_PRESENT;barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET;
        list->ResourceBarrier(1,&barrier);const float clear[4]={0.1f,0.2f,0.3f,1};list->ClearRenderTargetView(handle,clear,0,nullptr);
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);
        checked(list->Close(),"close list");ID3D12CommandList *lists[]={list.Get()};queue->ExecuteCommandLists(1,lists);
        checked(swapchain->Present(0,0),"present");checked(queue->Signal(fence.Get(),frame+1),"signal");
        checked(fence->SetEventOnCompletion(frame+1,event),"fence completion");require(WaitForSingleObject(event,10000)==WAIT_OBJECT_0,"frame completed");
        MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
    }
    for(const auto name:{L"UnchartedPhotoModeFix.addon64",L"UnchartedChloeGear.addon64"})
    {
        auto module=GetModuleHandleW(name);require(module!=nullptr,"add-on loaded automatically");
        require(GetProcAddress(module,"AUTHOR")==nullptr,"personal author metadata absent");
        auto title=reinterpret_cast<const char **>(GetProcAddress(module,"NAME"));require(title&&*title&&**title,"add-on name");
        std::printf("Loaded: %s\n",*title);
    }
    const auto gear=GetModuleHandleW(L"UnchartedChloeGear.addon64");
    const auto waist_mask=reinterpret_cast<std::uint32_t (*)()>(GetProcAddress(gear,"UnchartedChloeGear_WaistHiddenMaskV1"));
    const auto legacy_waist=reinterpret_cast<bool (*)()>(GetProcAddress(gear,"UnchartedChloeGear_WaistHiddenV1"));
    require(waist_mask&&legacy_waist,"new selective and legacy master equipment exports");
    require(waist_mask()==0&&!legacy_waist(),"equipment exports remain inactive outside supported game");
    CloseHandle(event);DestroyWindow(window);
    std::puts("PASS: local full add-on runtime, automatic discovery and 12 D3D12 frames.");
}
