#include <Windows.h>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <chrono>
#include <dxgi1_4.h>
#include "../src/accessory_gpu_transfer.hpp"

static unsigned memory_reads=0;
static BOOL WINAPI counted_read(HANDLE process,LPCVOID source,LPVOID output,SIZE_T bytes,SIZE_T *copied)
{++memory_reads;return ReadProcessMemory(process,source,output,bytes,copied);}
#define ReadProcessMemory counted_read
#include "../src/native_accessory_output.hpp"
#undef ReadProcessMemory

static unsigned checks=0;
static void require(bool value,const char *why)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
static void success(HRESULT result,const char *why){require(SUCCEEDED(result),why);}
namespace accessory::gpu
{
struct TransferTestAccess
{
    static void idle(Transfers &value)
    {
        // A native submission must not wait behind maintenance of an idle
        // pool. A timeout releases the lock before reporting failure.
        AcquireSRWLockExclusive(&value.gate_);
        auto worker=std::async(std::launch::async,[&]{value.collect();return value.has_recorded();});
        const bool finished=worker.wait_for(std::chrono::seconds(1))==std::future_status::ready;
        ReleaseSRWLockExclusive(&value.gate_);
        require(finished&&!worker.get(),"idle collect/submission never acquire pool gate");
    }
    static void counts(const Transfers &value,unsigned recorded,unsigned active)
    {
        require(value.recorded_pending_.load()==recorded,"recorded count follows native submission lifecycle");
        require(value.active_pending_.load()==active,"active count follows capture lifecycle");
    }
    static void failure_paths()
    {
        Transfers value;auto &entry=value.entries_[0];
        value.set_stage(entry,Transfers::Stage::recorded);counts(value,1,1);
        value.set_stage(entry,Transfers::Stage::failed);counts(value,0,1);
        value.release_entry(entry);counts(value,0,0);
        value.set_stage(entry,Transfers::Stage::recorded);
        value.set_stage(entry,Transfers::Stage::claimed);counts(value,0,1);
        value.set_stage(entry,Transfers::Stage::signal_failed);counts(value,0,1);
        value.set_stage(entry,Transfers::Stage::submitted);counts(value,0,1);
        value.set_stage(entry,Transfers::Stage::failed);counts(value,0,1);
        value.release_entry(entry);counts(value,0,0);
    }
};
struct OutputTestAccess
{
    inline static bool interested=false,change_branch=false;
    inline static unsigned native_calls=0,callbacks=0;
    inline static void *expected_cloth=nullptr;
    static bool wants(void *,void *cloth){return interested&&cloth==expected_cloth;}
    static void native(void *cloth,void *skin,void *binding,void *temporary,std::uint32_t bytes)
    {
        ++native_calls;require(cloth==expected_cloth&&skin==reinterpret_cast<void *>(2)&&
            binding==reinterpret_cast<void *>(3)&&temporary==reinterpret_cast<void *>(4)&&bytes==123,
            "output preserves all five native arguments");
        if(change_branch)static_cast<std::byte *>(cloth)[0x68B]=std::byte{0};
    }
    static void after(void *,void *){++callbacks;}
    static void run()
    {
        NativeOutput output;output.original_=native;output.callback_=after;output.interested_=wants;
        NativeOutput::instance_=&output;
        auto invoke=[] {NativeOutput::hook(expected_cloth,reinterpret_cast<void *>(2),reinterpret_cast<void *>(3),reinterpret_cast<void *>(4),123);};
        expected_cloth=reinterpret_cast<void *>(1);invoke();
        require(native_calls==1&&callbacks==0&&memory_reads==0,"idle output makes no native memory queries");
        std::array<std::byte,0x700> cloth{};expected_cloth=cloth.data();interested=true;
        cloth[0x68B]=std::byte{1};invoke();
        require(native_calls==2&&callbacks==1&&memory_reads==2,"held GPU output checks branch before and after native work");
        change_branch=true;invoke();
        require(native_calls==3&&callbacks==1&&memory_reads==4,"changed GPU branch prevents accessory copy");
        change_branch=false;invoke();
        require(native_calls==4&&callbacks==1&&memory_reads==5,"CPU branch remains transparent");
        NativeOutput::instance_=nullptr;
    }
};
}

int main()
{
    using namespace accessory::gpu;
    OutputTestAccess::run();TransferTestAccess::failure_paths();
    Transfers transfers;TransferTestAccess::idle(transfers);transfers.enable();
    TransferTestAccess::idle(transfers);
    Com<IDXGIFactory4> factory;Com<IDXGIAdapter> adapter;Com<ID3D12Device> device;
    success(CreateDXGIFactory1(__uuidof(IDXGIFactory4),reinterpret_cast<void **>(factory.put())),"DXGI factory");
    success(factory->EnumWarpAdapter(__uuidof(IDXGIAdapter),reinterpret_cast<void **>(adapter.put())),"isolated software adapter");
    success(D3D12CreateDevice(adapter.get(),D3D_FEATURE_LEVEL_11_0,__uuidof(ID3D12Device),reinterpret_cast<void **>(device.put())),"WARP D3D12 device");
    Com<ID3D12CommandQueue> queue;D3D12_COMMAND_QUEUE_DESC queue_desc{};
    success(device->CreateCommandQueue(&queue_desc,__uuidof(ID3D12CommandQueue),reinterpret_cast<void **>(queue.put())),"native queue");
    Com<ID3D12CommandAllocator> allocator;Com<ID3D12GraphicsCommandList> list;
    success(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,__uuidof(ID3D12CommandAllocator),reinterpret_cast<void **>(allocator.put())),"allocator");
    success(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.get(),nullptr,__uuidof(ID3D12GraphicsCommandList),reinterpret_cast<void **>(list.put())),"list");
    const auto buffer=[&](D3D12_HEAP_TYPE heap,D3D12_RESOURCE_FLAGS flags,D3D12_RESOURCE_STATES state)
    {
        D3D12_HEAP_PROPERTIES properties{};properties.Type=heap;properties.CreationNodeMask=properties.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC description{};description.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;description.Width=64;
        description.Height=1;description.DepthOrArraySize=description.MipLevels=1;description.SampleDesc.Count=1;
        description.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;description.Flags=flags;Com<ID3D12Resource> resource;
        success(device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&description,state,nullptr,
            __uuidof(ID3D12Resource),reinterpret_cast<void **>(resource.put())),"transfer resource");return resource;
    };
    auto target=buffer(D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_DEST);
    auto upload=buffer(D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_FLAG_NONE,D3D12_RESOURCE_STATE_GENERIC_READ);
    std::array<std::byte,64> expected{};for(unsigned i=0;i<expected.size();++i)expected[i]=std::byte(i);
    void *mapped=nullptr;D3D12_RANGE empty{0,0};success(upload->Map(0,&empty,&mapped),"map fixture");
    std::memcpy(mapped,expected.data(),expected.size());upload->Unmap(0,nullptr);
    list->CopyBufferRegion(target.get(),0,upload.get(),0,64);
    D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={target.get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
    list->ResourceBarrier(1,&barrier);
    const Buffer view{list.get(),target.get(),0,64};
    auto first=transfers.capture(view);require(first!=0&&transfers.has_recorded(),"capture publishes recorded work");
    TransferTestAccess::counts(transfers,1,1);
    const auto submit=[&]
    {
        Transfers::Batch batch;transfers.prepare_submission(list.get(),queue.get(),batch);
        require(batch.count>0&&!transfers.has_recorded(),"claim clears only recorded state");
        success(list->Close(),"close native list");ID3D12CommandList *lists[]{list.get()};queue->ExecuteCommandLists(1,lists);
        transfers.finish_submission(batch);
    };
    const auto take=[&](Ticket ticket)
    {
        std::vector<std::byte> bytes;Result result=Result::pending;
        const auto deadline=GetTickCount64()+3000;
        while(result==Result::pending&&GetTickCount64()<deadline){result=transfers.take(ticket,bytes);if(result==Result::pending)Sleep(1);}
        require(result==Result::ready&&bytes==std::vector<std::byte>(expected.begin(),expected.end()),"actual copied palette bytes match");
    };
    submit();take(first);TransferTestAccess::counts(transfers,0,0);TransferTestAccess::idle(transfers);
    success(allocator->Reset(),"reset completed allocator");success(list->Reset(allocator.get(),nullptr),"reset completed list");
    expected.fill(std::byte{0xAB});require(transfers.restore(view,expected),"record restore");
    auto second=transfers.capture(view);require(second!=0,"record capture after restore");TransferTestAccess::counts(transfers,2,2);
    submit();take(second);transfers.collect();TransferTestAccess::counts(transfers,0,0);
    success(allocator->Reset(),"reset completed allocator again");success(list->Reset(allocator.get(),nullptr),"reset completed list again");
    auto cancelled=transfers.capture(view);transfers.cancel(cancelled);
    require(transfers.has_recorded(),"cancelled recording must still be submitted before reclamation");
    submit();const auto deadline=GetTickCount64()+3000;
    while(transfers.view().pending&&GetTickCount64()<deadline){transfers.collect();Sleep(1);}
    TransferTestAccess::counts(transfers,0,0);TransferTestAccess::idle(transfers);
    std::printf("Accessory idle paths and actual WARP capture/restore/cancel: %u checks passed.\n",checks);
}
