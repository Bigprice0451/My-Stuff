#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
using Microsoft::WRL::ComPtr;
unsigned checks=0;
void require(bool ok,const char *message){++checks;if(!ok)throw std::runtime_error(message);}
void checked(HRESULT h,const char *message){require(SUCCEEDED(h),message);}
std::vector<char> read(const std::filesystem::path &p){std::ifstream s(p,std::ios::binary);require(bool(s),"shader file");return {std::istreambuf_iterator<char>(s),{}};}
int main(int argc,char **argv)try {
    require(argc==2,"expected recorder shader directory");
    ComPtr<IDXGIFactory4> factory;checked(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"factory");
    ComPtr<IDXGIAdapter> adapter;checked(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)),"WARP");
    const auto folder=std::filesystem::path(argv[1]);
    auto resolve=read(folder/"9344b7b534a168e2c165f66b044a1c35cf42656bee6c80abb16f969afbdff796.dxbc");
    auto prepass=read(folder/"7c0ce0f98712aa61c4ae3c3b6015d76f4da14b72c04ff85ecfaa331864ffbfc0.dxbc");
    for(int iteration=0;iteration<2;++iteration){
        ComPtr<ID3D12Device> device;checked(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"device");
        auto module=GetModuleHandleW(L"ShadowFixture.addon64");require(module!=nullptr,"actual ReShade loaded fixture");
        auto set=reinterpret_cast<void (*)(int)>(GetProcAddress(module,"SetBlendEnabled"));
        auto binds=reinterpret_cast<std::uint64_t (*)()>(GetProcAddress(module,"BlendBindings"));
        auto live=reinterpret_cast<unsigned (*)()>(GetProcAddress(module,"BlendLive"));
        auto failures=reinterpret_cast<std::uint64_t (*)()>(GetProcAddress(module,"BlendFailures"));
        auto identify=reinterpret_cast<int (*)(const void *,std::size_t)>(GetProcAddress(module,"IdentifyShader"));
        require(set&&binds&&live&&failures&&identify,"fixture exports");require(live()==0,"fresh device ownership");set(1);
        require(identify(resolve.data(),resolve.size())==0&&identify(prepass.data(),prepass.size())==1,"full native identities");
        auto changed=resolve;changed.back()^=1;require(identify(changed.data(),changed.size())==-1,"changed bytes fail closed");
        auto create=[&](const std::vector<char> &code,ComPtr<ID3D12RootSignature> &root){
            checked(device->CreateRootSignature(0,code.data(),code.size(),IID_PPV_ARGS(&root)),"native root");
            require(root!=nullptr,"embedded root found");D3D12_COMPUTE_PIPELINE_STATE_DESC d{};d.pRootSignature=root.Get();d.CS={code.data(),code.size()};ComPtr<ID3D12PipelineState> p;
            checked(device->CreateComputePipelineState(&d,IID_PPV_ARGS(&p)),"native and replacement PSOs");return p;
        };
        ComPtr<ID3D12RootSignature> r0,r1;auto p0=create(resolve,r0);require(live()==1,"first pass cloned");
        ComPtr<ID3D12CommandAllocator> allocator;checked(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"allocator");
        ComPtr<ID3D12GraphicsCommandList> list;checked(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"list");
        auto before=binds();list->SetPipelineState(p0.Get());require(binds()==before,"partial pass pair remains native");
        auto p1=create(prepass,r1);require(live()==2&&failures()==0,"both clones use native root layouts");
        list->SetPipelineState(p0.Get());require(binds()==++before,"resolve replacement live");
        set(0);list->SetPipelineState(p1.Get());require(binds()==before,"toggle off uses original pipeline");
        set(1);list->SetPipelineState(p1.Get());require(binds()==++before,"prepass replacement live");
        checked(list->Close(),"close");list.Reset();allocator.Reset();p0.Reset();p1.Reset();r0.Reset();r1.Reset();
        require(live()==0&&failures()==0,"native retirement releases clones");device.Reset();
    }
    std::cout<<"Actual ReShade cascade integration: "<<checks<<" checks passed; no game launched.\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}
