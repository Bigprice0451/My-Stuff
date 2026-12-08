#pragma once
#include "performance_capture.hpp"

#include "native_photo_freeze.hpp"
#include "native_accessory_gpu_guard.generated.hpp"
#include <MinHook.h>

namespace accessory::gpu
{
// OutputJointsOnly receives five arguments, including the caller's fifth
// uint32_t count/temporary-buffer byte range. Forward all five unchanged.
// The callback runs synchronously after native Dispatch recording and before
// KickJob's final tracked UAV -> NON_PIXEL_SHADER_RESOURCE transition.
class NativeOutput
{
public:
    using AfterOutput=void (*)(void *user,void *cloth);
    using Interested=bool (*)(void *user,void *cloth);
    bool install(std::uintptr_t base,std::size_t image_size,AfterOutput callback,void *user,Interested interested)
    {
        if(installed_)return true;
        if(!base||!callback||!interested||instance_||image_size<guard::output_rva+guard::output.size())return false;
        if(!matches(base,guard::output_rva,guard::output)||
           !matches(base,guard::output_caller_rva,guard::output_caller))return false;
        callback_=callback;user_=user;interested_=interested;instance_=this;
        void *target=reinterpret_cast<void *>(base+guard::output_rva);
        if(MH_CreateHook(target,reinterpret_cast<void *>(&hook),reinterpret_cast<void **>(&original_))!=MH_OK)
        {instance_=nullptr;return false;}
        if(MH_EnableHook(target)!=MH_OK)
        {MH_RemoveHook(target);original_=nullptr;instance_=nullptr;return false;}
        installed_=true;return true;
    }
    bool installed()const{return installed_;}
private:
    friend struct OutputTestAccess;
    using Output=void (*)(void *,void *,void *,void *,std::uint32_t);
    template<class Bytes> static bool matches(std::uintptr_t base,std::uintptr_t rva,const Bytes &expected)
    {Bytes actual{};return native_photo::read(base+rva,actual)&&actual==expected;}
    static void hook(void *cloth,void *current_skinning,void *binding,void *temporary,std::uint32_t bytes)
    {
        performance_capture::Scope timing(performance_capture::Site::cloth_output);
        auto &self=*instance_;const auto address=reinterpret_cast<std::uintptr_t>(cloth);
        // Most output belongs to ordinary gameplay or foreign cloth. The
        // synchronous owner scope can reject it without two kernel reads.
        if(!self.interested_(self.user_,cloth))
        {self.original_(cloth,current_skinning,binding,temporary,bytes);return;}
        std::uint8_t before=0,after=0;
        const bool gpu=native_photo::read(address+0x68B,before)&&before==1;
        self.original_(cloth,current_skinning,binding,temporary,bytes);
        // +68B selects the reviewed GPU dispatch branch. Other native branches
        // are transparent; their resource/state contract is not the same.
        if(gpu&&native_photo::read(address+0x68B,after)&&after==1)self.callback_(self.user_,cloth);
    }
    Output original_=nullptr;AfterOutput callback_=nullptr;void *user_=nullptr;bool installed_=false;
    Interested interested_=nullptr;
    inline static NativeOutput *instance_=nullptr;
};
}
