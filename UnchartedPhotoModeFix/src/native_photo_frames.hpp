#pragma once
#include "native_photo_camera.hpp"
#include "photo_frame_layout.hpp"
#include <MinHook.h>
#include <atomic>

namespace native_photo_frames
{
class Runtime
{
public:
    bool install(std::uintptr_t base,bool hash_verified)
    {
        if(!hash_verified||!base||instance_)return false;
        constexpr std::array<std::uint8_t,14> entry{0x48,0x81,0xEC,0xF8,0x02,0x00,0x00,0x48,0x8B,0x05,0x2A,0xFC,0x92,0x01};
        constexpr std::array<std::uint8_t,5> call{0xE8,0xD5,0x2B,0xAA,0x00};
        std::array<std::uint8_t,14> actual{};std::array<std::uint8_t,5> actual_call{};
        if(!native_photo::read(base+draw_rva,actual)||actual!=entry||
            !native_photo::read(base+frame_call_rva,actual_call)||actual_call!=call)return false;
        const auto init=MH_Initialize();if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)return false;
        void *site=reinterpret_cast<void *>(base+draw_rva);
        if(MH_CreateHook(site,reinterpret_cast<void *>(&draw),reinterpret_cast<void **>(&original_))!=MH_OK)return false;
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&draw),&pinned))
        {MH_RemoveHook(site);return false;}
        base_=base;instance_=this;
        if(MH_EnableHook(site)!=MH_OK){instance_=nullptr;MH_RemoveHook(site);return false;}
        installed_=true;return true;
    }
    void set(bool value){enabled_.store(value,std::memory_order_release);}
    bool enabled()const{return enabled_.load(std::memory_order_acquire);}
    bool installed()const{return installed_;}
private:
    friend struct TestAccess;
    using Draw=void (*)(void *,const photo_frame::Quad *,float);
    static constexpr std::uintptr_t draw_rva=0x16C4F40,frame_call_rva=0xC22366;
    inline static Runtime *instance_=nullptr;
    std::uintptr_t base_=0;Draw original_=nullptr;
    std::atomic<bool> enabled_{false};bool installed_=false;
    // This exact call is on the native Photo Mode draw callback. It initializes
    // an unbatched context containing the currently loaded native texture.
    // Other callers (including the game logo and all ordinary HUD) bypass us.
    static __declspec(noinline) void draw(void *context,const photo_frame::Quad *quad,float alpha)
    {
        auto &self=*instance_;
        if(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=self.base_+frame_call_rva+5||!self.enabled()||
            !self.render(context,quad,alpha))self.original_(context,quad,alpha);
    }
    bool render(void *context,const photo_frame::Quad *quad,float alpha)
    {
        std::uint8_t active=0;std::uintptr_t batch=0;
        std::array<std::uint32_t,2> resolution{};std::int32_t index=0,status=0;
        native_photo_camera::AssetReference config{};
        std::uint32_t generation=0,count=0;std::uintptr_t table=0,path=0;
        photo_frame::Quad source{};
        if(!native_photo::read(base_+0x3EC258C,active)||active!=1||
            !native_photo::read(reinterpret_cast<std::uintptr_t>(context),batch)||batch||
            !native_photo::read(reinterpret_cast<std::uintptr_t>(quad),source)||!photo_frame::native_fullscreen(source)||
            !native_photo::read(base_+0x66E7050,resolution)||
            !native_photo::read(base_+0x3EC26A4,status)||status<3||status>5||
            !native_photo::read(base_+0x3EC26A0,index)||index<=0|| // loaded frame, not a pending selection
            !native_photo::read(base_+native_photo_camera::layout::config_ref,config)||!config.data||!config.resource||
            !native_photo::read(config.resource+0x58,generation)||generation!=config.generation||
            !native_photo::read(config.data+0x418,count)||count>64||static_cast<unsigned>(index)>=count||
            !native_photo::read(config.data+0x420,table)||!table||
            !native_photo::read(table+static_cast<unsigned>(index)*24+8,path)||!path)return false;
        // Names identify artwork, so profiles survive localized/reordered menus.
        // Keep this stack-only and bounded; the native asset is still owned by
        // its draw callback. No archive edits or redistributed frame files.
        std::array<char,128> name{};
        if(!native_photo::read(path,name)||!std::memchr(name.data(),0,name.size()))return false;
        const auto layout=photo_frame::make_layout(photo_frame::find_profile(name.data()),resolution[0],resolution[1]);
        if(!layout.count)return false;
        for(unsigned i=0;i<layout.count;++i)
        {
            const auto part=photo_frame::slice(source,layout.strips[i]);
            original_(context,&part,alpha);
        }
        return true;
    }
};
}
