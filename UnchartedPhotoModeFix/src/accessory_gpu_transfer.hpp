#pragma once

#include <Windows.h>
#include <d3d12.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace accessory::gpu
{
// Native COM only. In particular, never route these copies through ReShade's
// structure-by-value resource APIs (MSVC/MinGW ABI mismatch).
template<class T> class Com
{
public:
    Com()=default;
    explicit Com(T *value):value_(value){if(value_)value_->AddRef();}
    Com(const Com &other):Com(other.value_){}
    Com(Com &&other)noexcept:value_(std::exchange(other.value_,nullptr)){}
    Com &operator=(Com other)noexcept{std::swap(value_,other.value_);return *this;}
    ~Com(){if(value_)value_->Release();}
    T *get()const{return value_;}
    T *operator->()const{return value_;}
    explicit operator bool()const{return value_!=nullptr;}
    T **put(){reset();return &value_;}
    void reset(){if(auto *old=std::exchange(value_,nullptr))old->Release();}
private:
    T *value_=nullptr;
};

inline bool resource_description(ID3D12Resource *resource,D3D12_RESOURCE_DESC &description)
{
    if(!resource)return false;
    // ID3D12Resource vtable slot 10, using the Windows COM explicit aggregate
    // return ABI. This is the signature in mingw-w64 d3d12.h's C vtable and
    // WIDL_EXPLICIT_AGGREGATE_RETURNS declaration: (This, output pointer).
    // Calling the default MinGW C++ GetDesc() by value is deliberately avoided.
    using Describe=D3D12_RESOURCE_DESC *(STDMETHODCALLTYPE *)(ID3D12Resource *,D3D12_RESOURCE_DESC *);
    void **vtable=nullptr;std::memcpy(&vtable,static_cast<void *>(resource),sizeof(vtable));
    Describe describe=nullptr;std::memcpy(&describe,vtable+10,sizeof(describe));
    return describe&&describe(resource,&description)==&description;
}

struct Buffer
{
    ID3D12GraphicsCommandList *list=nullptr;
    ID3D12Resource *resource=nullptr;
    std::uint64_t offset=0;
    std::size_t bytes=0;
};
using Ticket=std::uint64_t;
enum class Result { unknown,pending,ready,failed };

class Transfers
{
public:
    // Enough for three rigs with many deferred frames, but never an unbounded
    // allocation when the renderer stops submitting. Pool objects are reused
    // after their private fence completes; no committed resource per frame.
    static constexpr std::size_t capacity=96;
    static constexpr std::size_t max_bytes=109*48;
    struct View {std::uint32_t pending=0;std::uint64_t recorded=0,completed=0,rejected=0;bool available=false;};
    struct Submission
    {
        std::size_t slot=0;Ticket ticket=0;std::uint64_t value=0;
        Com<ID3D12CommandQueue> queue;Com<ID3D12Fence> fence;
    };
    struct Batch {std::array<Submission,capacity> entries{};std::size_t count=0;};

    Transfers()=default;
    Transfers(const Transfers &)=delete;
    Transfers &operator=(const Transfers &)=delete;

    // The guarded submission adapter enables recording only after its detour
    // is installed. The add-on is process-pinned; do not destroy this manager
    // while native command lists containing its transfers can still execute.
    void enable(){Guard guard(gate_);enabled_=true;}
    bool available()const{Guard guard(gate_);return enabled_;}
    bool has_recorded()const
    {
        // Called by every native GPU submission worker, including gameplay
        // with no accessory edits. Do not serialize those workers on our pool.
        return recorded_pending_.load(std::memory_order_acquire)!=0;
    }
    Ticket capture(const Buffer &buffer){return record(buffer,{},true);}
    bool restore(const Buffer &buffer,std::span<const std::byte> bytes)
    {return !bytes.empty()&&record(buffer,bytes,false)!=0;}

    Result take(Ticket ticket,std::vector<std::byte> &bytes)
    {
        Guard guard(gate_);collect_locked();
        for(auto &entry:entries_)
        {
            if(!ticket||entry.ticket!=ticket||!entry.capture)continue;
            if(entry.stage==Stage::ready)
            {
                void *mapped=nullptr;const D3D12_RANGE read{0,entry.bytes};
                if(FAILED(entry.staging->Map(0,&read,&mapped))||!mapped)
                {release_entry(entry);return Result::failed;}
                bool copied=false;
                try{bytes.resize(entry.bytes);std::memcpy(bytes.data(),mapped,entry.bytes);copied=true;}
                catch(const std::bad_alloc &){}
                const D3D12_RANGE written{0,0};entry.staging->Unmap(0,&written);
                release_entry(entry);return copied?Result::ready:Result::failed;
            }
            if(entry.stage==Stage::failed){release_entry(entry);return Result::failed;}
            return Result::pending;
        }
        return Result::unknown;
    }
    void cancel(Ticket ticket)
    {
        Guard guard(gate_);
        for(auto &entry:entries_)if(entry.ticket==ticket&&ticket)entry.cancelled=true;
        collect_locked();
    }
    void cancel_all()
    {
        Guard guard(gate_);
        for(auto &entry:entries_)if(entry.stage!=Stage::free)entry.cancelled=true;
        collect_locked();
    }
    void collect()
    {
        if(!active_pending_.load(std::memory_order_acquire))return;
        Guard guard(gate_);collect_locked();
    }
    View view()const
    {
        Guard guard(gate_);View view{0,recorded_,completed_,rejected_,enabled_};
        for(const auto &entry:entries_)if(entry.stage!=Stage::free)++view.pending;
        return view;
    }

    // Called BEFORE the original native submission worker, only for its type-0
    // records. It claims exact native list identities, retaining the queue and
    // fence before native wrappers can be recycled. It does not signal yet.
    void prepare_submission(ID3D12GraphicsCommandList *list,ID3D12CommandQueue *queue,Batch &batch)
    {
        if(!list||!queue||batch.count==capacity)return;
        Guard guard(gate_);
        for(std::size_t i=0;i<entries_.size()&&batch.count<capacity;++i)
        {
            auto &entry=entries_[i];
            if(entry.stage!=Stage::recorded||entry.list.get()!=list)continue;
            Com<ID3D12Device> device;
            if(FAILED(queue->GetDevice(__uuidof(ID3D12Device),reinterpret_cast<void **>(device.put())))||
               device.get()!=entry.device.get())continue;
            auto &submission=batch.entries[batch.count++];
            submission.slot=i;submission.ticket=entry.ticket;submission.value=entry.fence_value;
            submission.queue=Com<ID3D12CommandQueue>(queue);submission.fence=entry.fence;
            entry.queue=submission.queue;set_stage(entry,Stage::claimed);
        }
    }
    // Called only AFTER original 19CC390 returns: both of its Execute sites
    // have returned by this point. A per-entry fence avoids cross-queue ordering
    // mistakes that a single global increasing fence would introduce.
    void finish_submission(Batch &batch)
    {
        for(std::size_t i=0;i<batch.count;++i)
        {
            const auto &submission=batch.entries[i];
            const auto hr=submission.queue->Signal(submission.fence.get(),submission.value);
            Guard guard(gate_);auto &entry=entries_[submission.slot];
            if(entry.ticket!=submission.ticket||entry.stage!=Stage::claimed)continue;
            set_stage(entry,SUCCEEDED(hr)?Stage::submitted:Stage::signal_failed);
        }
    }

private:
    friend struct TransferTestAccess;
    struct Guard
    {SRWLOCK &lock;explicit Guard(SRWLOCK &value):lock(value){AcquireSRWLockExclusive(&lock);}~Guard(){ReleaseSRWLockExclusive(&lock);}};
    enum class Stage {free,recorded,claimed,submitted,signal_failed,ready,failed};
    struct Entry
    {
        Ticket ticket=0;Stage stage=Stage::free;bool capture=false,cancelled=false;
        std::size_t bytes=0,allocated=0;std::uint64_t fence_value=0;
        D3D12_HEAP_TYPE heap=D3D12_HEAP_TYPE_CUSTOM;
        Com<ID3D12Device> device;
        Com<ID3D12GraphicsCommandList> list;
        Com<ID3D12Resource> target,staging;
        Com<ID3D12Fence> fence;
        Com<ID3D12CommandQueue> queue;
    };
    static void transition(ID3D12GraphicsCommandList *list,ID3D12Resource *resource,
                           D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    // All stage transitions hold gate_. Counts publish only whether work
    // exists; readers must still take gate_ before accessing a pool entry.
    // Pool preparation resets only a free entry and cannot affect these counts.
    void set_stage(Entry &entry,Stage next)
    {
        const auto previous=entry.stage;
        entry.stage=next;
        if(previous==Stage::recorded&&next!=Stage::recorded)recorded_pending_.fetch_sub(1,std::memory_order_release);
        if(previous!=Stage::recorded&&next==Stage::recorded)recorded_pending_.fetch_add(1,std::memory_order_release);
        if(previous==Stage::free&&next!=Stage::free)active_pending_.fetch_add(1,std::memory_order_release);
        if(previous!=Stage::free&&next==Stage::free)active_pending_.fetch_sub(1,std::memory_order_release);
    }
    void release_entry(Entry &entry)
    {
        entry.list.reset();entry.target.reset();entry.queue.reset();
        entry.ticket=0;set_stage(entry,Stage::free);entry.bytes=0;entry.cancelled=false;
        // Keep only reusable owned staging/fence/device. Never recycle native
        // resource identity or a list while its copy may still execute.
    }
    static bool prepare_pool(Entry &entry,ID3D12Device *device,std::size_t bytes,bool capture)
    {
        const auto heap=capture?D3D12_HEAP_TYPE_READBACK:D3D12_HEAP_TYPE_UPLOAD;
        if(entry.device.get()!=device||entry.heap!=heap||entry.allocated<bytes||
           entry.fence_value==std::numeric_limits<std::uint64_t>::max())
        {
            entry=Entry{};entry.device=Com<ID3D12Device>(device);
            D3D12_HEAP_PROPERTIES properties{};properties.Type=heap;
            properties.CreationNodeMask=1;properties.VisibleNodeMask=1;
            D3D12_RESOURCE_DESC description{};description.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            description.Width=max_bytes;description.Height=1;description.DepthOrArraySize=1;
            description.MipLevels=1;description.SampleDesc.Count=1;description.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if(FAILED(device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&description,
                capture?D3D12_RESOURCE_STATE_COPY_DEST:D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,
                __uuidof(ID3D12Resource),reinterpret_cast<void **>(entry.staging.put())))||
               FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,__uuidof(ID3D12Fence),
                reinterpret_cast<void **>(entry.fence.put()))))
            {entry=Entry{};return false;}
            entry.allocated=max_bytes;entry.heap=heap;
        }
        return bool(entry.staging)&&bool(entry.fence);
    }
    Ticket record(const Buffer &buffer,std::span<const std::byte> bytes,bool capture)
    {
        Guard guard(gate_);collect_locked();
        if(!enabled_||!buffer.list||!buffer.resource||!buffer.bytes||buffer.bytes>max_bytes||
           buffer.offset!=0||(!capture&&bytes.size()!=buffer.bytes))return reject();
        D3D12_RESOURCE_DESC description{};
        if(!resource_description(buffer.resource,description)||description.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER||
           description.Width!=buffer.bytes||!(description.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))return reject();
        Com<ID3D12Device> device,list_device;
        if(FAILED(buffer.resource->GetDevice(__uuidof(ID3D12Device),reinterpret_cast<void **>(device.put())))||
           FAILED(buffer.list->GetDevice(__uuidof(ID3D12Device),reinterpret_cast<void **>(list_device.put())))||
           device.get()!=list_device.get()||FAILED(device->GetDeviceRemovedReason()))return reject();
        Entry *selected=nullptr;
        for(auto &entry:entries_)
            if(entry.stage==Stage::free)
            {
                if(!selected)selected=&entry;
                if(entry.device.get()==device.get()&&entry.heap==(capture?D3D12_HEAP_TYPE_READBACK:D3D12_HEAP_TYPE_UPLOAD))
                {selected=&entry;break;}
            }
        if(!selected||!prepare_pool(*selected,device.get(),buffer.bytes,capture))return reject();
        auto &entry=*selected;
        if(!capture)
        {
            void *mapped=nullptr;const D3D12_RANGE read{0,0};
            if(FAILED(entry.staging->Map(0,&read,&mapped))||!mapped)return reject();
            std::memcpy(mapped,bytes.data(),bytes.size());
            const D3D12_RANGE written{0,bytes.size()};entry.staging->Unmap(0,&written);
        }
        // All fallible allocation/copy setup finishes before the first command.
        // Original OutputJointsOnly has left this resource in UAV. The native
        // tracker still sees UAV when KickJob subsequently records UAV->NPSR.
        entry.list=Com<ID3D12GraphicsCommandList>(buffer.list);entry.target=Com<ID3D12Resource>(buffer.resource);
        entry.bytes=buffer.bytes;entry.capture=capture;entry.cancelled=false;
        entry.ticket=++next_ticket_;if(!entry.ticket)entry.ticket=++next_ticket_;
        ++entry.fence_value;
        const auto copy_state=capture?D3D12_RESOURCE_STATE_COPY_SOURCE:D3D12_RESOURCE_STATE_COPY_DEST;
        transition(buffer.list,buffer.resource,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,copy_state);
        if(capture)buffer.list->CopyBufferRegion(entry.staging.get(),0,buffer.resource,0,buffer.bytes);
        else buffer.list->CopyBufferRegion(buffer.resource,0,entry.staging.get(),0,buffer.bytes);
        transition(buffer.list,buffer.resource,copy_state,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        // Publish after all commands have been recorded, before releasing the
        // same gate used by native submission to claim this list.
        set_stage(entry,Stage::recorded);
        ++recorded_;return entry.ticket;
    }
    Ticket reject(){++rejected_;return 0;}
    void collect_locked()
    {
        for(auto &entry:entries_)
        {
            if(entry.stage==Stage::free)continue;
            if(entry.stage==Stage::ready||entry.stage==Stage::failed)
            {if(entry.cancelled)release_entry(entry);continue;}
            if(FAILED(entry.device->GetDeviceRemovedReason()))
            {
                // Removed devices cannot execute queued copies. Keep a failed
                // result for capture callers; native resources can be released.
                entry.list.reset();entry.target.reset();entry.queue.reset();set_stage(entry,Stage::failed);
                if(!entry.capture||entry.cancelled)release_entry(entry);
                continue;
            }
            if(entry.stage==Stage::signal_failed&&SUCCEEDED(entry.queue->Signal(entry.fence.get(),entry.fence_value)))
                set_stage(entry,Stage::submitted);
            if(entry.stage!=Stage::submitted)continue;
            const auto complete=entry.fence->GetCompletedValue();
            if(complete==std::numeric_limits<std::uint64_t>::max())
            {
                entry.list.reset();entry.target.reset();entry.queue.reset();set_stage(entry,Stage::failed);
                if(!entry.capture||entry.cancelled)release_entry(entry);
            }
            else if(complete>=entry.fence_value)
            {
                ++completed_;entry.list.reset();entry.target.reset();entry.queue.reset();
                set_stage(entry,Stage::ready);if(!entry.capture||entry.cancelled)release_entry(entry);
            }
        }
    }
    mutable SRWLOCK gate_=SRWLOCK_INIT;
    std::atomic<unsigned> recorded_pending_{0},active_pending_{0};
    std::array<Entry,capacity> entries_{};
    Ticket next_ticket_=0;std::uint64_t recorded_=0,completed_=0,rejected_=0;
    bool enabled_=false;
};
}
