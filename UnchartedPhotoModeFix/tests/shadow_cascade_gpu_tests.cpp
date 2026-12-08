// Offline D3D12 WARP execution against the exact shaders retained by the recorder.
// No window, game process, hook, or installed file is involved.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
using Microsoft::WRL::ComPtr;
constexpr unsigned W=64,H=32,M=64;
unsigned checks=0;
void require(bool ok,const char *what){++checks;if(!ok)throw std::runtime_error(what);}
void checked(HRESULT h,const char *what){if(FAILED(h)){std::cerr<<std::hex<<h<<" ";throw std::runtime_error(what);}}
std::vector<char> bytes(const std::filesystem::path &path){std::ifstream f(path,std::ios::binary);require(bool(f),"shader file");return {std::istreambuf_iterator<char>(f),{}};}
struct F4 {float x=0,y=0,z=0,w=0;};
struct Shadow {std::array<F4,86> r{};};
struct Pass {F4 screen;std::array<unsigned,4> samples{7,8,0,0};F4 sun{0,0,1,0};unsigned count=8;};
static_assert(sizeof(Shadow)==1376 && offsetof(Pass,count)==48);
struct Gpu {
    ComPtr<ID3D12Device> device;ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;ComPtr<ID3D12RootSignature> root;ComPtr<ID3D12DescriptorHeap> heap;
    UINT stride=0;UINT64 serial=0;HANDLE event=nullptr;
    std::vector<ComPtr<ID3D12Resource>> uploads;
    Gpu(bool hardware){
        ComPtr<ID3D12Debug> debug;if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();
        ComPtr<IDXGIFactory4> factory;checked(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"factory");
        ComPtr<IDXGIAdapter> adapter;if(hardware)checked(factory->EnumAdapters(0,&adapter),"hardware adapter");else checked(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)),"WARP");
        checked(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"device");
        D3D12_FEATURE_DATA_D3D12_OPTIONS1 waves{};checked(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1,&waves,sizeof(waves)),"wave capabilities");
        std::cout<<(hardware?"Hardware":"WARP")<<" wave support="<<waves.WaveOps<<", lane range="<<waves.WaveLaneCountMin<<".."<<waves.WaveLaneCountMax<<"\n";
        require(waves.WaveOps,"native shader needs wave operations");
        D3D12_COMMAND_QUEUE_DESC q{};checked(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"queue");
        checked(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"allocator");
        checked(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"list");
        checked(list->Close(),"close");checked(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"fence");
        event=CreateEventW(nullptr,FALSE,FALSE,nullptr);require(event!=nullptr,"event");
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.NumDescriptors=9;hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        checked(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)),"heap");stride=device->GetDescriptorHandleIncrementSize(hd.Type);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,0}};
        D3D12_ROOT_PARAMETER params[4]{};
        for(unsigned i=0;i<2;++i){params[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;params[i].DescriptorTable={1,&ranges[i]};}
        for(unsigned i=2;i<4;++i){params[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;params[i].Descriptor.ShaderRegister=i-2;}
        D3D12_STATIC_SAMPLER_DESC samplers[2]{};
        for(unsigned i=0;i<2;++i){auto &s=samplers[i];s.Filter=i?D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT:D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            s.AddressU=s.AddressV=s.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;s.ShaderRegister=i;s.MaxLOD=D3D12_FLOAT32_MAX;
            s.ComparisonFunc=i?D3D12_COMPARISON_FUNC_LESS_EQUAL:D3D12_COMPARISON_FUNC_ALWAYS;s.MaxAnisotropy=1;}
        D3D12_ROOT_SIGNATURE_DESC rd{4,params,2,samplers,D3D12_ROOT_SIGNATURE_FLAG_NONE};ComPtr<ID3DBlob> blob,error;
        checked(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error),"serialize root");
        checked(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)),"root");
    }
    ~Gpu(){if(event)CloseHandle(event);}
    void begin(){uploads.clear();checked(allocator->Reset(),"reset allocator");checked(list->Reset(allocator.Get(),nullptr),"reset list");}
    void finish(){checked(list->Close(),"close list");ID3D12CommandList *lists[]={list.Get()};queue->ExecuteCommandLists(1,lists);
        checked(queue->Signal(fence.Get(),++serial),"signal");checked(fence->SetEventOnCompletion(serial,event),"wait fence");require(WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"GPU completion");}
    D3D12_CPU_DESCRIPTOR_HANDLE cpu(unsigned i){auto h=heap->GetCPUDescriptorHandleForHeapStart();h.ptr+=i*stride;return h;}
    D3D12_GPU_DESCRIPTOR_HANDLE gpu(unsigned i){auto h=heap->GetGPUDescriptorHandleForHeapStart();h.ptr+=i*stride;return h;}
    ComPtr<ID3D12Resource> buffer(UINT64 size,D3D12_HEAP_TYPE type,const void *data=nullptr){
        D3D12_HEAP_PROPERTIES hp{};hp.Type=type;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=size;d.Height=1;d.DepthOrArraySize=1;d.MipLevels=1;d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> r;checked(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,type==D3D12_HEAP_TYPE_READBACK?D3D12_RESOURCE_STATE_COPY_DEST:D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&r)),"buffer");
        if(data){void *p=nullptr;checked(r->Map(0,nullptr,&p),"upload map");std::memcpy(p,data,size);r->Unmap(0,nullptr);}return r;
    }
    void barrier(ID3D12Resource *r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){D3D12_RESOURCE_BARRIER x{};x.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;x.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};list->ResourceBarrier(1,&x);}
    ComPtr<ID3D12Resource> texture(unsigned w,unsigned h,unsigned layers,const std::vector<float> &data,bool output=false){
        D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC d{};
        d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=w;d.Height=h;d.DepthOrArraySize=static_cast<UINT16>(layers);d.MipLevels=1;d.Format=DXGI_FORMAT_R32_FLOAT;d.SampleDesc.Count=1;
        if(output)d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ComPtr<ID3D12Resource> r;checked(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,output?D3D12_RESOURCE_STATE_UNORDERED_ACCESS:D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&r)),"texture");
        if(output)return r;
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(layers);UINT64 size=0;device->GetCopyableFootprints(&d,0,layers,0,footprints.data(),nullptr,nullptr,&size);
        auto upload=buffer(size,D3D12_HEAP_TYPE_UPLOAD);void *p=nullptr;checked(upload->Map(0,nullptr,&p),"texture upload");
        for(unsigned i=0;i<layers;++i)for(unsigned y=0;y<h;++y)std::memcpy(static_cast<char *>(p)+footprints[i].Offset+y*footprints[i].Footprint.RowPitch,data.data()+(i*h+y)*w,w*4);
        upload->Unmap(0,nullptr);
        for(unsigned i=0;i<layers;++i){D3D12_TEXTURE_COPY_LOCATION a{},b{};a.pResource=r.Get();a.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;a.SubresourceIndex=i;
            b.pResource=upload.Get();b.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;b.PlacedFootprint=footprints[i];list->CopyTextureRegion(&a,0,0,0,&b,nullptr);}
        uploads.push_back(upload);barrier(r.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);return r;
    }
    void srv(ID3D12Resource *r,unsigned slot,unsigned layers=1,bool array=false){D3D12_SHADER_RESOURCE_VIEW_DESC v{};v.Format=DXGI_FORMAT_R32_FLOAT;v.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if(array){v.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2DARRAY;v.Texture2DArray.MipLevels=1;v.Texture2DArray.ArraySize=layers;}else{v.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;v.Texture2D.MipLevels=1;}device->CreateShaderResourceView(r,&v,cpu(slot));}
    ComPtr<ID3D12PipelineState> pipeline(const std::vector<char> &code){D3D12_COMPUTE_PIPELINE_STATE_DESC d{};d.pRootSignature=root.Get();d.CS={code.data(),code.size()};ComPtr<ID3D12PipelineState> p;
        auto status=device->CreateComputePipelineState(&d,IID_PPV_ARGS(&p));if(FAILED(status)){ComPtr<ID3D12InfoQueue> info;if(SUCCEEDED(device.As(&info)))for(UINT64 i=0;i<info->GetNumStoredMessages();++i){SIZE_T size=0;info->GetMessage(i,nullptr,&size);std::vector<char> memory(size);auto message=reinterpret_cast<D3D12_MESSAGE *>(memory.data());if(SUCCEEDED(info->GetMessage(i,message,&size)))std::cerr<<message->pDescription<<"\n";}}
        checked(status,"compute pipeline");return p;}
    std::vector<float> run(ID3D12PipelineState *pipeline,bool pre,const Shadow &shadow,Pass pass,const std::vector<float> &depth,const std::vector<float> &maps,float coc,unsigned layers=4){
        begin();const auto d=texture(W*2,H*2,1,depth),m=texture(M,M,layers,maps),c=texture(W,H,1,std::vector<float>(W*H,coc)),out=texture(W,H,1,{},true);
        std::array<float,8*64*2> offsets{};for(unsigned i=0;i<offsets.size();++i)offsets[i]=float(int((i*97)%251)-125)/125;
        auto pattern=buffer(sizeof(offsets),D3D12_HEAP_TYPE_UPLOAD,offsets.data());D3D12_SHADER_RESOURCE_VIEW_DESC pv{};pv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;pv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;pv.Buffer.NumElements=512;pv.Buffer.StructureByteStride=8;device->CreateShaderResourceView(pattern.Get(),&pv,cpu(0));
        srv(d.Get(),1);srv(m.Get(),2,layers,true);srv(c.Get(),3);srv(d.Get(),4);srv(m.Get(),5,layers,true);srv(c.Get(),6);srv(c.Get(),7);
        D3D12_UNORDERED_ACCESS_VIEW_DESC u{};u.Format=DXGI_FORMAT_R32_FLOAT;u.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;device->CreateUnorderedAccessView(out.Get(),nullptr,&u,cpu(8));
        std::array<char,1536> shadowData{};std::memcpy(shadowData.data(),&shadow,sizeof(shadow));auto cbShadow=buffer(shadowData.size(),D3D12_HEAP_TYPE_UPLOAD,shadowData.data());
        std::array<char,256> passData{};std::memcpy(passData.data(),&pass,sizeof(pass));auto cbPass=buffer(passData.size(),D3D12_HEAP_TYPE_UPLOAD,passData.data());
        ID3D12DescriptorHeap *heaps[]={heap.Get()};list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(root.Get());list->SetPipelineState(pipeline);
        list->SetComputeRootDescriptorTable(0,gpu(pre?4:0));list->SetComputeRootDescriptorTable(1,gpu(8));
        list->SetComputeRootConstantBufferView(2,(pre?cbShadow:cbPass)->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(3,(pre?cbPass:cbShadow)->GetGPUVirtualAddress());list->Dispatch(W/8,H/8,1);
        barrier(out.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        auto desc=out->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 size=0;device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&size);auto readback=buffer(size,D3D12_HEAP_TYPE_READBACK);
        D3D12_TEXTURE_COPY_LOCATION dst{},src{};src.pResource=out.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=footprint;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);finish();
        void *p=nullptr;checked(readback->Map(0,nullptr,&p),"readback");std::vector<float> result(W*H);for(unsigned y=0;y<H;++y)std::memcpy(result.data()+y*W,static_cast<char *>(p)+footprint.Offset+y*footprint.Footprint.RowPitch,W*4);readback->Unmap(0,nullptr);return result;
    }
};
void close(const std::vector<float> &a,const std::vector<float> &b,const char *what,float tolerance=0.0002f){
    float delta=0;for(unsigned i=0;i<a.size();++i){require(std::isfinite(a[i])&&std::isfinite(b[i]),"finite output");delta=std::max(delta,std::abs(a[i]-b[i]));}
    if(delta>tolerance)std::cerr<<what<<" max error="<<delta<<"\n";require(delta<=tolerance,what);
}
int main(int argc,char **argv)try{
    require(argc==3||argc==4,"usage: test build/shadow_blend prepared-native [--hardware]");Gpu g(argc==4&&std::string(argv[3])=="--hardware");
    std::filesystem::path build=argv[1],capture=argv[2];
    const char *hashes[]={"9344b7b534a168e2c165f66b044a1c35cf42656bee6c80abb16f969afbdff796","7c0ce0f98712aa61c4ae3c3b6015d76f4da14b72c04ff85ecfaa331864ffbfc0"};
    Shadow s;s.r[0]={10,20,40,80};s.r[1]={80,80,80,80};s.r[2]={0.0005f,0.001f,0.002f,0.004f};s.r[74]={1,0,0,1};s.r[76]={1.f/W,1.f/H,0,0};s.r[82]={0,0,1,0};s.r[83]={0.1f,0,0,0};s.r[72]={10,0,0.07f,0.01f};s.r[73]={2,0,0.02f,0};
    for(unsigned i=0;i<8;++i){s.r[4+i]={float(i+1),0,0,0};s.r[12+i]={0.02f/(i+1),0.03f/(i+1),0,0};s.r[20+i*3]={0.003f,0,0,0.5f};s.r[21+i*3]={0,0.003f,0,0.5f};s.r[22+i*3]={0,0,0.001f,0.4f};}
    Pass p;p.screen={0.012f,0.018f,-0.384f,-0.288f};
    std::vector<float> maps(M*M*4);for(unsigned i=0;i<maps.size();++i)maps[i]=0.38f+float((i*37)%127)/127*0.08f;
    for(unsigned pre=0;pre<2;++pre){
        auto native=g.pipeline(bytes(capture/(std::string(hashes[pre])+".dxbc")));
        auto reference=g.pipeline(bytes(build/(pre?"prepass_reference.dxbc":"resolve_reference.dxbc")));
        auto blend=g.pipeline(bytes(build/(pre?"prepass_blend.dxbc":"resolve_blend.dxbc")));
        for(float z:{3.f,9.f,10.f,12.f,19.f,25.f,39.f,60.f,90.f}){
            std::vector<float> depth(W*H*4,1.f/z);
            auto a=g.run(native.Get(),pre,s,p,depth,maps,0.1f),b=g.run(reference.Get(),pre,s,p,depth,maps,0.1f);
            close(a,b,"reconstructed native equivalence");
            if(z==3||z==12||z==25||z==60||z==90)close(a,g.run(blend.Get(),pre,s,p,depth,maps,0.1f),"unchanged outside band");
        }
        for(unsigned pattern=0;pattern<3;++pattern){
            std::vector<float> depth(W*H*4);
            for(unsigned y=0;y<H*2;++y)for(unsigned x=0;x<W*2;++x){
                const float z=pattern==0?3.f+float((x*11+y*7)%89):pattern==1?8.f+0.0004f*x+0.0006f*y:((x^y)&1?9.f:30.f);
                depth[y*W*2+x]=1.f/z;
            }
            close(g.run(native.Get(),pre,s,p,depth,maps,0.05f),g.run(reference.Get(),pre,s,p,depth,maps,0.05f),"native equivalence on slopes, discontinuities and mixed cascades");
        }
        // A deliberately abrupt native boundary. The next map is lit and the
        // current map shadowed. Sample a moving surface across the first split.
        auto constantMaps=maps;for(unsigned i=0;i<constantMaps.size();++i)constantMaps[i]=i<M*M?0.2f:0.8f;
        float previous=pre?1.f:0.f;float largest=0;
        for(unsigned step=0;step<=31;++step){float z=8.5f+step*0.05f;std::vector<float> depth(W*H*4,1.f/z);
            auto result=g.run(blend.Get(),pre,s,p,depth,constantMaps,0.f);float value=result[16*W+32];
            if(step){largest=std::max(largest,std::abs(value-previous));require(pre?value<=previous+0.0001f:value>=previous-0.0001f,"monotone transition");}previous=value;
        }
        require(largest<0.07f,"bounded smooth transition across native split");
        // Missing next layer and uncovered projection must take the native path.
        auto guarded=s;guarded.r[23].w=2;
        std::vector<float> depth(W*H*4,1.f/9.5f);
        close(g.run(native.Get(),pre,guarded,p,depth,maps,0.1f),g.run(blend.Get(),pre,guarded,p,depth,maps,0.1f),"coverage guard");
        close(g.run(native.Get(),pre,s,p,depth,maps,0.1f,1),g.run(blend.Get(),pre,s,p,depth,maps,0.1f,1),"array extent guard");
    }
    std::cout<<"Offline D3D12 shadow shaders: "<<checks<<" checks passed; native equivalence, unchanged exterior, continuous boundaries, coverage and layer guards.\n";
    return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}
