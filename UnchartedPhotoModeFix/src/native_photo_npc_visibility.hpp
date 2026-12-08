#pragma once
#include "native_photo_freeze.hpp"
#include "native_photo_options_guards.hpp"
#include <MinHook.h>
#include <atomic>

namespace native_photo_options
{
// Extend native "hide everyone" with the player and owned cloth exceptions. The
// original callback still classifies characters, owns hide/show flags and
// handles attachments. Never edit mesh or renderer visibility independently.
class NpcVisibility
{
public:
    struct Context
    {
        std::int32_t mode=0,phase=0;
        std::uint8_t carrying=0,padding[7]{};
        std::uintptr_t overrides=0;
    };
    static_assert(sizeof(Context)==24);
    using Callback=bool (*)(void *,const Context *);
    bool install(std::uintptr_t base)
    {
        if(installed_)return true;
        if(!base||instance_)return false;
        // Initialization of the options adapter has checked these signatures,
        // but recheck the actual hook site immediately before installation.
        for(const auto &guard:layout::guards)if(guard.rva==layout::visibility_callback)
        {
            std::array<std::uint8_t,32> bytes{};SIZE_T copied=0;
            if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(base+guard.rva),bytes.data(),guard.size,&copied)||
                copied!=guard.size||std::memcmp(bytes.data(),guard.bytes.data(),guard.size))return false;
        }
        const auto init=MH_Initialize();if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)return false;
        auto *site=reinterpret_cast<void *>(base+layout::visibility_callback);
        if(MH_CreateHook(site,reinterpret_cast<void *>(&hook),reinterpret_cast<void **>(&original_))!=MH_OK)return false;
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&hook),&pinned))
        {MH_RemoveHook(site);original_=nullptr;return false;}
        base_=base;instance_=this;
        if(MH_EnableHook(site)!=MH_OK)
        {instance_=nullptr;MH_RemoveHook(site);original_=nullptr;return false;}
        installed_=true;return true;
    }
    bool installed()const{return installed_;}
    bool enabled()const{return enabled_.load(std::memory_order_acquire);}
    void set(bool value){enabled_.store(installed_&&value,std::memory_order_release);}
private:
    friend struct TestAccess;
    bool installed_=false;
    std::uintptr_t base_=0;
    Callback original_=nullptr;
    std::atomic<bool> enabled_{false};
    inline static NpcVisibility *instance_=nullptr;
    static bool hook(void *actor,const Context *context)
    {
        auto &self=*instance_;
        if(!self.enabled()||!context||context->mode!=5||context->phase==2)return self.original_(actor,context);
        std::uint8_t active=0;
        struct Handle {std::uintptr_t slot;std::uint32_t generation,padding;} handle{};
        std::uintptr_t player=0;std::uint32_t generation=0;
        // The native owner uses this exact handle + generation test. A stale
        // player handle never causes an unrelated actor to become exempt.
        const bool player_valid=native_photo::read(self.base_+0x3EC258C,active)&&active==1&&
            native_photo::read(self.base_+0x3EEBE80,handle)&&handle.slot&&handle.generation&&
            native_photo::read(handle.slot+8,player)&&player&&
            native_photo::read(player+0xBC,generation)&&generation==handle.generation;
        bool preserve=player_valid&&player==reinterpret_cast<std::uintptr_t>(actor);
        if(player_valid&&!preserve&&actor)
        {
            const auto child=reinterpret_cast<std::uintptr_t>(actor);
            std::uintptr_t vtable=0,slot=0,parent=0;std::uint32_t type=0,parent_generation=0;
            // ProcessLimb owns hair, braid and necklace. Its scene-tree parent
            // is not necessarily Chloe; use the same explicit +4E0 character
            // handle as the maintained native cloth adapter, never a name.
            preserve=native_photo::read(child,vtable)&&vtable==self.base_+0x2BAF780&&
                native_photo::read(child+0x38,type)&&type==0xE5A1DFE0&&
                native_photo::read(child+0x4E0,slot)&&slot==handle.slot&&
                native_photo::read(child+0x4E8,parent_generation)&&parent_generation==handle.generation&&
                native_photo::read(slot+8,parent)&&parent==player;
        }
        // During an owner transition, fail visible rather than hiding Chloe.
        if(!player_valid||preserve)
        {
            auto player_context=*context;player_context.mode=0;
            return self.original_(actor,&player_context);
        }
        return self.original_(actor,context);
    }
};
}
