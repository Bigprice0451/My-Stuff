#pragma once
#include "native_photo_freeze.hpp"
#include "supported_game.hpp"
#include "ultrawide_policy.hpp"
#include <MinHook.h>
#include <atomic>

namespace native_ultrawide
{
class Runtime
{
public:
    enum class Status { unavailable,ready,conflicting_mod };
    struct Layout
    {
        std::uintptr_t frame,aspect,frustum,aspect_caller,main_caller_1,main_caller_2;
        std::uintptr_t output_size,frame_slot_1,frame_slot_2;
        std::size_t main_camera_offset,cinematic_insets_offset;
    };
    static constexpr Layout lost_legacy_layout()
    {
        return {0x160A940,0x17B01C0,0x17391F0,0x17AD662,0x149116,0x1A3E64E,
            0x66E7048,0x6B18088,0x6B18090,0x10910,0x1113C};
    }
    static constexpr Layout uncharted4_layout()
    {
        return {0x151F7E0,0x16BEDB0,0x16454D0,0x16BC252,0x13F486,0x19452DE,
            0x6532F08,0x6A41238,0x6A41240,0x108B0,0x110DC};
    }
    bool install(std::uintptr_t base,bool hash_verified,
                 supported_game::Target target=supported_game::Target::lost_legacy)
    {
        if(instance_||!base||!hash_verified)return false;
        if(GetModuleHandleW(L"UnchartedLOTCCore.dll")||GetModuleHandleW(L"Uncharted LOTC.addon")||
            GetModuleHandleW(L"UnchartedUltrawideRose.asi"))
        {status_.store(Status::conflicting_mod);return false;}
        struct Guard {std::uintptr_t rva;std::array<std::uint8_t,24> bytes;std::size_t size;};
        constexpr Guard tll_guards[]={
            {0x160A940,{0x48,0x8B,0xC4,0x57,0x48,0x81,0xEC,0xB0,0,0,0,0xC5,0xF8,0x29,0x70,0xC8},16},
            {0x17B01C0,{0x40,0x53,0x48,0x83,0xEC,0x30,0x48,0x8B,0xDA,0x45,0x85,0xC0,0x74,0x5E},14},
            {0x17391F0,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x60,0x48,0x8B,0xFA},13},
            {0x17AD65D,{0xE8,0x5E,0x2B,0,0,0xC5,0xF8,0x28,0xD8},9},
            {0x160B398,{0x48,0x8B,0x84,0x24,0xC8,0,0,0,0x48,0x89,0x87,0x3C,0x11,0x01,0},15},
            {0x160B250,{0x48,0x8B,0x0D,0xF9,0xBD,0x0D,0x05},7},
            {0x149102,{0x49,0x8B,0x96,0x10,0x09,0x01,0,0x48,0x8D,0x8C,0x24,0x10,0x01,0,0,0xE8},16}
        };
        constexpr Guard u4_guards[]={
            {0x151F7E0,{0x48,0x8B,0xC4,0x57,0x48,0x81,0xEC,0xB0,0,0,0,0xC5,0xF8,0x29,0x70,0xC8},16},
            {0x16BEDB0,{0x40,0x53,0x48,0x83,0xEC,0x30,0x48,0x8B,0xDA,0x45,0x85,0xC0,0x74,0x5E},14},
            {0x16454D0,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x60,0x48,0x8B,0xFA},13},
            {0x16BC24D,{0xE8,0x5E,0x2B,0,0,0xC5,0xF8,0x28,0xD8},9},
            {0x1520238,{0x48,0x8B,0x84,0x24,0xC8,0,0,0,0x48,0x89,0x87,0xDC,0x10,0x01,0},15},
            {0x15200F0,{0x48,0x8B,0x0D,0x19,0x2E,0x01,0x05},7},
            {0x13F472,{0x49,0x8B,0x96,0xB0,0x08,0x01,0,0x48,0x8D,0x8C,0x24,0x10,0x01,0,0,0xE8},16}
        };
        layout_=target==supported_game::Target::uncharted4?uncharted4_layout():lost_legacy_layout();
        const Guard *guards=target==supported_game::Target::uncharted4?u4_guards:tll_guards;
        const std::size_t guard_count=target==supported_game::Target::uncharted4?std::size(u4_guards):std::size(tll_guards);
        for(std::size_t index=0;index<guard_count;++index)
        {
            const auto &guard=guards[index];
            std::array<std::uint8_t,24> actual{};SIZE_T read=0;
            if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(base+guard.rva),actual.data(),guard.size,&read)||
                read!=guard.size||!std::equal(actual.begin(),actual.begin()+guard.size,guard.bytes.begin()))return false;
        }
        const auto init=MH_Initialize();if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)return false;
        void *sites[]={reinterpret_cast<void *>(base+layout_.frame),reinterpret_cast<void *>(base+layout_.aspect),reinterpret_cast<void *>(base+layout_.frustum)};
        void *callbacks[]={reinterpret_cast<void *>(&update_frame),reinterpret_cast<void *>(&resolve_aspect),reinterpret_cast<void *>(&make_frustum)};
        void **originals[]={reinterpret_cast<void **>(&original_frame_),reinterpret_cast<void **>(&original_aspect_),reinterpret_cast<void **>(&original_frustum_)};
        unsigned created=0;
        for(;created<3;++created)
            if(MH_CreateHook(sites[created],callbacks[created],originals[created])!=MH_OK)break;
        if(created!=3){for(unsigned i=0;i<created;++i)MH_RemoveHook(sites[i]);return false;}
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&update_frame),&pinned))
        {for(auto site:sites)MH_RemoveHook(site);return false;}
        base_=base;instance_=this;
        unsigned enabled=0;
        for(;enabled<3;++enabled)if(MH_EnableHook(sites[enabled])!=MH_OK)break;
        if(enabled!=3)
        {
            for(unsigned i=0;i<enabled;++i)MH_DisableHook(sites[i]);
            for(auto site:sites)MH_RemoveHook(site);
            instance_=nullptr;base_=0;return false;
        }
        status_.store(Status::ready,std::memory_order_release);return true;
    }
    void request(bool value){requested_.store(value,std::memory_order_release);}
    bool requested()const{return requested_.load(std::memory_order_acquire);}
    Status status()const{return status_.load(std::memory_order_acquire);}
    ultrawide::Dimensions dimensions()const
    {
        const auto packed=observed_dimensions_.load();
        return {std::uint32_t(packed),std::uint32_t(packed>>32)};
    }
private:
    friend struct TestAccess;
    // Lost Legacy fixture aliases retained for the existing assembly harness.
    static constexpr std::uintptr_t frame_rva=0x160A940,aspect_rva=0x17B01C0,frustum_rva=0x17391F0;
    static constexpr std::size_t render_camera_bytes=0x3E4;
    using Frame=void (*)(void *,void *);
    using Aspect=float (*)(void *,std::uint64_t,unsigned);
    using Frustum=bool (*)(void *,const void *,float,float);
    Frame original_frame_=nullptr;Aspect original_aspect_=nullptr;Frustum original_frustum_=nullptr;
    std::uintptr_t base_=0;
    Layout layout_=lost_legacy_layout();
    std::atomic<Status> status_{Status::unavailable};std::atomic<bool> requested_{false};
    std::atomic<std::uint64_t> observed_dimensions_{0},corrected_frames_{0},expanded_frustums_{0};
    inline static Runtime *instance_=nullptr;
    // A thread-local marker, not a lock or native callback authorization scope.
    // Only the dimension update's existing aspect query may be overridden.
    inline static thread_local bool updating_dimensions_=false;
    bool active()const{return status()==Status::ready&&requested();}
    ultrawide::Dimensions output_size()const
    {
        ultrawide::Dimensions size{};
        native_photo::read(base_+layout_.output_size,size);return size;
    }
    static void update_frame(void *previous,void *next)
    {
        auto &self=*instance_;
        const bool outer=updating_dimensions_;
        updating_dimensions_=self.active();
        self.original_frame_(previous,next);
        updating_dimensions_=outer;
        const auto size=self.output_size();
        self.observed_dimensions_.store(std::uint64_t(size.width)|(std::uint64_t(size.height)<<32));
        if(!self.active()||!ultrawide::supported(size))return;
        // These are this frame's computed cinematic insets. The engine writes
        // fresh values every frame, so disabling requires no stale restoration.
        const std::uint64_t no_insets=0;
        std::memcpy(static_cast<std::byte *>(next)+self.layout_.cinematic_insets_offset,&no_insets,sizeof(no_insets));
        self.corrected_frames_.fetch_add(1,std::memory_order_relaxed);
    }
    static __declspec(noinline) float resolve_aspect(void *settings,std::uint64_t dimensions,unsigned mode)
    {
        auto &self=*instance_;
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        const auto original=self.original_aspect_(settings,dimensions,mode);
        const ultrawide::Dimensions size{std::uint32_t(dimensions),std::uint32_t(dimensions>>32)};
        if(updating_dimensions_&&caller==self.base_+self.layout_.aspect_caller&&ultrawide::supported(size))return ultrawide::aspect(size);
        return original;
    }
    bool main_camera(const void *camera,std::uintptr_t caller)const
    {
        // This exact frame-setup call loads frame->mainRenderCamera directly.
        if(caller==base_+layout_.main_caller_1)return true;
        if(caller!=base_+layout_.main_caller_2)return false;
        for(const auto slot:{layout_.frame_slot_1,layout_.frame_slot_2})
        {
            std::uintptr_t frame=0,main=0;
            if(native_photo::read(base_+slot,frame)&&frame&&native_photo::read(frame+layout_.main_camera_offset,main)&&
                main==reinterpret_cast<std::uintptr_t>(camera))return true;
        }
        return false;
    }
    static __declspec(noinline) bool make_frustum(void *output,const void *camera,float near_plane,float far_plane)
    {
        auto &self=*instance_;
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        // Reject unrelated views before querying process memory. This hook is
        // shared by secondary passes; only these two main-view call sites can
        // ever use our margin. Keep the native result identical on every exit.
        if(!self.active()||(caller!=self.base_+self.layout_.main_caller_1&&caller!=self.base_+self.layout_.main_caller_2))
            return self.original_frustum_(output,camera,near_plane,far_plane);
        if(!ultrawide::supported(self.output_size())||!self.main_camera(camera,caller))
            return self.original_frustum_(output,camera,near_plane,far_plane);
        // The clone is consumed synchronously by the original plane builder;
        // it never escapes or changes the camera used to render the picture.
        alignas(16) std::array<std::byte,0x3F0> copy{};
        std::memcpy(copy.data(),camera,render_camera_bytes);
        float inverse_aspect=0,cotangent=0;
        std::memcpy(&inverse_aspect,copy.data()+0x390,4);std::memcpy(&cotangent,copy.data()+0x394,4);
        if(copy[0x3E0]!=std::byte{0}||!ultrawide::expand_visibility(inverse_aspect,cotangent))
            return self.original_frustum_(output,camera,near_plane,far_plane);
        std::memcpy(copy.data()+0x394,&cotangent,4);
        self.expanded_frustums_.fetch_add(1,std::memory_order_relaxed);
        return self.original_frustum_(output,copy.data(),near_plane,far_plane);
    }
};
}
