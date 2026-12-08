#pragma once
#include "native_photo_freeze.hpp"
#include "photo_dof_policy.hpp"
#include <MinHook.h>

namespace native_photo_dof
{
// Native frame setup is the point where camera settings become the PC post
// processing parameters. A later scene-property override can disable DOF even
// when Photo Mode requested it. Reconcile only the current native frame, after
// that override. No frame pointer escapes this callback and no global graphics
// option, gameplay camera, shader, or source post-property is changed.
class Runtime
{
public:
    bool install(std::uintptr_t base)
    {
        if(instance_||!base)return false;
        constexpr std::array<std::uint8_t,28> entry{0x48,0x8B,0xC4,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xEC,0x60,0x04,0x00,0x00,0x48,0xC7,0x44,0x24,0x78,0xFE,0xFF,0xFF,0xFF};
        std::array<std::uint8_t,28> actual{};
        if(!native_photo::read(base+setup_rva,actual)||actual!=entry)return false;
        constexpr std::array<std::uint8_t,7> final_switch{0x41,0x88,0x9E,0xD8,0x09,0x01,0x00};
        std::array<std::uint8_t,7> actual_switch{};
        if(!native_photo::read(base+0x149A7A,actual_switch)||actual_switch!=final_switch)return false;
        const auto init=MH_Initialize();if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)return false;
        void *site=reinterpret_cast<void *>(base+setup_rva);
        if(MH_CreateHook(site,reinterpret_cast<void *>(&setup),reinterpret_cast<void **>(&original_))!=MH_OK)return false;
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&setup),&pinned))
        {MH_RemoveHook(site);return false;}
        base_=base;instance_=this;
        if(MH_EnableHook(site)!=MH_OK){instance_=nullptr;MH_RemoveHook(site);return false;}
        return true;
    }
private:
    friend struct TestAccess;
    inline static Runtime *instance_=nullptr;
    static constexpr std::uintptr_t setup_rva=0x147C80;
    using Setup=void (*)(void *);
    Setup original_=nullptr;std::uintptr_t base_=0;
    static void setup(void *frame)
    {
        auto &self=*instance_;self.original_(frame);
        std::uint8_t active=0,dof=0;
        const auto address=reinterpret_cast<std::uintptr_t>(frame);
        if(!native_photo::read(self.base_+0x3EC258C,active)||!active||
            !native_photo::read(self.base_+0x3EC2919,dof)||dof>1)return;
        photo_dof::Input input{};input.photo_active=true;input.requested=dof!=0;
        std::array<float,2> lens{};
        if(!native_photo::read(address+0x1090C,input.post_mask)||
            !native_photo::read(address+0x127CC,input.focal_length)||
            !native_photo::read(self.base_+0x3EC293C,input.strength)||
            !native_photo::read(self.base_+0x3FE0F28,lens))return;
        input.focus=lens[0];input.aperture=lens[1];
        const auto decision=photo_dof::resolve(input);
        if(decision==photo_dof::Decision::preserve)return;
        const std::uint8_t enabled=decision==photo_dof::Decision::enable?1:0;
        if(enabled)
        {
            // Native PC lens conversion already incorporates blur strength.
            // Apply it regardless of which Photo Mode camera owns the view.
            const float photo_near=0.01f;
            std::memcpy(reinterpret_cast<void *>(address+0x127D0),&input.aperture,4);
            std::memcpy(reinterpret_cast<void *>(address+0x127D4),&photo_near,4);
            std::memcpy(reinterpret_cast<void *>(address+0x127D8),&input.focus,4);
        }
        std::memcpy(reinterpret_cast<void *>(address+0x109D8),&enabled,1);
    }
};
}
