#pragma once

#include "accessory_gpu_transfer.hpp"
#include "performance_capture.hpp"
#include "native_photo_freeze.hpp"
#include "native_accessory_gpu_guard.generated.hpp"
#include <MinHook.h>
#include <type_traits>

namespace accessory::gpu
{
// This is the real submission worker, not KickJob's deferred enqueue. Its RDX
// batch owns count(+18), array(+20), 80-byte records. Type 0 at record+49 closes
// and executes the command list (wrapper at+0, native list at wrapper+8) on the
// native queue at record+10. Both Execute sites finish before the return.
// See Verification/native-accessory-shape-submission-20260907.json.
class NativeSubmission
{
public:
    explicit NativeSubmission(Transfers &transfers):transfers_(transfers){}
    bool install(std::uintptr_t base,std::size_t image_size)
    {
        if(installed_)return true;
        if(!base||image_size<guard::worker_rva+guard::worker.size()||instance_)return false;
        if(!matches(base,guard::worker_rva,guard::worker)||
           !matches(base,guard::worker_switch_rva,guard::worker_switch))return false;
        instance_=this;void *target=reinterpret_cast<void *>(base+guard::worker_rva);
        if(MH_CreateHook(target,reinterpret_cast<void *>(&hook),reinterpret_cast<void **>(&original_))!=MH_OK)
        {instance_=nullptr;return false;}
        if(MH_EnableHook(target)!=MH_OK)
        {MH_RemoveHook(target);original_=nullptr;instance_=nullptr;return false;}
        installed_=true;transfers_.enable();return true;
    }
    bool installed()const{return installed_;}
private:
    using Worker=void (*)(void *,void *);
    template<class Bytes> static bool matches(std::uintptr_t base,std::uintptr_t rva,const Bytes &expected)
    {Bytes actual{};return native_photo::read(base+rva,actual)&&actual==expected;}
    static void hook(void *context,void *incoming)
    {
        performance_capture::Scope timing(performance_capture::Site::gpu_submission);
        auto &self=*instance_;
        if(!self.transfers_.has_recorded()){performance_capture::measure(performance_capture::Site::gpu_native,[&]{self.original_(context,incoming);});return;}
        self.submit_recorded(context,incoming);
    }
    // The bounded batch owns many COM references. Keep its stack frame and
    // construction/destruction off every ordinary native submission call.
    __declspec(noinline) void submit_recorded(void *context,void *incoming)
    {
        auto &self=*this;
        Transfers::Batch batch;
        const auto address=reinterpret_cast<std::uintptr_t>(incoming);
        std::uint32_t count=0;std::uintptr_t records=0;
        if(native_photo::read(address+0x18,count)&&count<=65536&&
           native_photo::read(address+0x20,records)&&records>=0x10000&&
           records<=std::numeric_limits<std::uintptr_t>::max()-std::uint64_t{count}*0x50)
        {
            for(std::uint32_t i=0;i<count&&batch.count<Transfers::capacity;++i)
            {
                std::array<std::byte,0x50> record{};
                if(!native_photo::read(records+std::uint64_t{i}*0x50,record))break;
                if(record[0x49]!=std::byte{0})continue;
                std::uintptr_t wrapper=0,list=0,queue=0;
                std::memcpy(&wrapper,record.data(),8);std::memcpy(&queue,record.data()+0x10,8);
                if(wrapper<0x10000||queue<0x10000||!native_photo::read(wrapper+8,list)||list<0x10000)continue;
                self.transfers_.prepare_submission(reinterpret_cast<ID3D12GraphicsCommandList *>(list),
                    reinterpret_cast<ID3D12CommandQueue *>(queue),batch);
            }
        }
        // Never hold the manager's lock across native reconciliation/Close/
        // Execute/Wait. Signal only after this exact batch was submitted.
        performance_capture::measure(performance_capture::Site::gpu_native,[&]{self.original_(context,incoming);});
        self.transfers_.finish_submission(batch);
    }
    Transfers &transfers_;Worker original_=nullptr;bool installed_=false;
    inline static NativeSubmission *instance_=nullptr;
};
}
