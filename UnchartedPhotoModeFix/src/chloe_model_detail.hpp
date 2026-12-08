#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include "body_gear_visibility.hpp"

namespace chloe_model_detail
{
// These are native render-instance and frame-copy layouts, not a replacement
// rig. See CHLOE-MODEL-DETAIL.md for the producer, ownership and fallback rules.
template<class T> T read(const void *p, std::size_t offset)
{
    T value{};
    std::memcpy(&value, static_cast<const std::uint8_t *>(p)+offset, sizeof value);
    return value;
}
template<class T> void write(void *p, std::size_t offset, T value)
{ std::memcpy(static_cast<std::uint8_t *>(p)+offset, &value, sizeof value); }

inline bool address(const void *p)
{
    const auto a=reinterpret_cast<std::uintptr_t>(p);
    return a>=0x10000 && a<0x0000800000000000ULL && (a&7)==0;
}

// Called only while the renderer owns the source instance. Match the current
// generation AND exact membership; a recycled entity ID alone is insufficient.
// No cached engine pointers, allocation, locks, strings or VirtualQuery here.
inline bool extend_range(const void *source, void *frame_detail,
                         const void *player, std::uint32_t generation,
                         std::uintptr_t player_vtable)
{
    if(!address(source)||!address(frame_detail)||!address(player)||!generation ||
       read<std::uint32_t>(source,0x250)!=generation ||
       read<std::uint32_t>(player,0xBC)!=generation ||
       read<std::uintptr_t>(player,0)!=player_vtable ||
       read<std::uint32_t>(player,0x170)!=0x3F334972) return false;
    const auto visual=read<const void *>(player,0x198);
    if(!address(visual))return false;
    const auto groups=read<const std::uint8_t *>(visual,8);
    const auto count=read<std::uint32_t>(visual,0x14);
    if(!address(groups)||!count||count>32)return false;
    const auto lod=read<std::uint32_t>(source,0x110);
    if(lod>=16 || read<std::uint32_t>(frame_detail,0x10)!=lod)return false;
    for(std::uint32_t g=0;g<count;++g)
    {
        const auto group=groups+g*0x250;
        const auto levels=read<std::uint8_t>(group,0x242);
        if(levels<3||levels>16||lod>=levels ||
           read<const void *>(group,lod*0x20)!=source)continue;
        // Keep the last level and all shadow/material ranges unchanged. Native
        // facial detail and shadow passes can require a different LOD mesh.
        if(lod==levels-1)return false;
        const auto highest=read<const void *>(group,0);
        const auto farthest=read<const void *>(group,(levels-1)*0x20);
        if(!address(highest)||!address(farthest) ||
           !address(read<const void *>(group,0x10)) ||
           read<std::uint32_t>(highest,0x110)!=0 ||
           read<std::uint32_t>(farthest,0x110)!=levels-1)return false;
        const float end=read<float>(farthest,0x114);
        const float begin=read<float>(source,0x114);
        const float old_end=read<float>(source,0x118);
        if(!std::isfinite(end)||end<=0 ||!std::isfinite(begin)||!std::isfinite(old_end)||
           begin<0||old_end<begin||old_end>end ||
           read<float>(highest,0x114)!=0 ||
           read<float>(frame_detail,0x14)!=begin ||
           read<float>(frame_detail,0x18)!=old_end)return false;
        write(frame_detail,0x14,lod==0?0.0f:end);
        write(frame_detail,0x18,end);
        return true;
    }
    return false;
}

class Runtime
{
public:
    bool shoes() const { return keep_shoes_.load(std::memory_order_relaxed); }
    void set_shoes(bool value) { keep_shoes_.store(value,std::memory_order_relaxed); }
    bool has_shoes() const {
        const auto seen=shoe_generation_.load(std::memory_order_relaxed);
        return seen && seen==observed_generation_.load(std::memory_order_relaxed);
    }
    bool alternate() const { return alternate_.load(std::memory_order_relaxed); }
    void select_alternate(bool enabled) { alternate_.store(enabled,std::memory_order_relaxed); }
    bool has_paired_geometry() const
    {
        const auto seen=paired_generation_.load(std::memory_order_relaxed);
        return seen && seen==observed_generation_.load(std::memory_order_relaxed);
    }
    bool requested() const { return enabled_.load(std::memory_order_relaxed); }
    void request(bool enabled) { enabled_.store(enabled,std::memory_order_relaxed); }
    bool ready() const { return ready_.load(std::memory_order_acquire); }
    std::uint64_t applied() const { return applied_.load(std::memory_order_relaxed); }
    const char *error() const { return error_; }
    bool install(std::uintptr_t base,std::size_t size)
    {
        if(attempted_)return ready()&&base_==base;
        attempted_=true;
        if(instance_.load()||!base||base>std::numeric_limits<std::uintptr_t>::max()-size ||
           !matches(base,size,copy_rva,std::array<std::uint8_t,17>{
               0x40,0x55,0x56,0x57,0x48,0x83,0xEC,0x30,0xC5,0xF8,0x10,0x41,0x20,0xC5,0xF8,0x11,0x02}) ||
           !matches(base,size,0x181B687,std::array<std::uint8_t,8>{
               0x48,0x8B,0xCF,0xE8,0x01,0x53,0x11,0x00}) ||
           !matches(base,size,0x1930A51,std::array<std::uint8_t,33>{
               0x8B,0x81,0x10,0x01,0x00,0x00,0x48,0x8B,0xF2,0x41,0x89,0x40,0x10,
               0x8B,0x81,0x14,0x01,0x00,0x00,0x41,0x89,0x40,0x14,
               0x8B,0x81,0x18,0x01,0x00,0x00,0x41,0x89,0x40,0x18}) ||
           !matches(base,size,0x193147A,std::array<std::uint8_t,17>{
               0x41,0x8B,0x4D,0x08,0x8B,0xC1,0xC1,0xE8,0x02,0xA8,0x01,0x0F,0x84,0x83,0x00,0x00,0x00}) ||
           !matches(base,size,0x19314C9,std::array<std::uint8_t,40>{
               0x49,0x23,0x4C,0xD5,0x38,0x4D,0x03,0x82,0x90,0x01,0x00,0x00,0x48,0xF7,0xD9,0x1B,0xD2,
               0x41,0xFF,0xC1,0x41,0x8B,0x40,0x20,0x81,0xE2,0x00,0x00,0x02,0x00,0x0F,0xBA,0xF0,0x11,
               0x0B,0xD0,0x41,0x89,0x50,0x20}) ||
           size<=player_handle_rva+16 || size<=player_vtable_rva+8)
            return fail("Chloe model detail: unsupported native layout; original detail retained.");
        const auto init=MH_Initialize();
        if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)
            return fail("Chloe model detail: hook library unavailable.");
        const auto site=reinterpret_cast<void *>(base+copy_rva);
        if(MH_CreateHook(site,reinterpret_cast<void *>(&copy),reinterpret_cast<void **>(&original_))!=MH_OK)
            return fail("Chloe model detail: frame hook could not be prepared.");
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(&copy),&pinned))
        {
            MH_RemoveHook(site);
            return fail("Chloe model detail: module could not be pinned.");
        }
        base_=base;instance_.store(this,std::memory_order_release);
        // Optional companion state only; this remains the single authoritative
        // native frame-copy hook. Gear owns persistence and its own inventory.
        if (const auto module = GetModuleHandleW(L"UnchartedChloeGear.addon64"))
        {
            const auto mask_query=reinterpret_cast<GearMask>(GetProcAddress(module,"UnchartedChloeGear_WaistHiddenMaskV1"));
            const auto query = reinterpret_cast<GearEnabled>(GetProcAddress(module, "UnchartedChloeGear_WaistHiddenV1"));
            HMODULE companion = nullptr;
            const auto address=mask_query?reinterpret_cast<LPCWSTR>(mask_query):reinterpret_cast<LPCWSTR>(query);
            if(address&&GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,address,&companion))
            {gear_mask_=mask_query;gear_enabled_=query;}
        }
        if(MH_EnableHook(site)!=MH_OK)
        {
            MH_DisableHook(site);
            return fail("Chloe model detail: activation failed; original detail retained.");
        }
        ready_.store(true,std::memory_order_release);error_=nullptr;return true;
    }
private:
    std::atomic<bool> alternate_{false},keep_shoes_{true};
    std::atomic<std::uint32_t> shoe_generation_{0};
    std::atomic<std::uint32_t> paired_generation_{0},observed_generation_{0};
    using Copy=void (*)(void *,void *,void *,std::uint32_t,std::uint64_t);
    static constexpr std::uintptr_t copy_rva=0x1930990, normal_return_rva=0x181B68F;
    static constexpr std::uintptr_t player_handle_rva=0x3EEBE80, player_vtable_rva=0x2A4BFE8;
    template<std::size_t N> static bool matches(std::uintptr_t base,std::size_t size,std::uintptr_t rva,
                                               const std::array<std::uint8_t,N> &bytes)
    {return rva<size&&N<=size-rva&&std::memcmp(reinterpret_cast<const void *>(base+rva),bytes.data(),N)==0;}
    bool fail(const char *message){error_=message;return false;}
    static void copy(void *source,void *frame,void *detail,std::uint32_t index,std::uint64_t frame_id)
    {
        auto *self=instance_.load(std::memory_order_acquire);
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        self->original_(source,frame,detail,index,frame_id);
        if(!self->ready())return;
        const bool main_frame=caller==self->base_+normal_return_rva;
        // All copies receive the same paired mesh selection. Keep optional
        // equipment and view-distance changes confined to the foreground.
        // Auxiliary passes can start with a narrower native mask. Intersect
        // that pass's own selection after the normal owner and asset checks.
        // Skipping it on inequality lets stock garments through.
        if(!address(source)||!address(frame))return;
        const auto hidden=!main_frame?0:self->gear_mask_?self->gear_mask_()&waist_accessories::all:
            waist_accessories::effective(self->gear_enabled_&&self->gear_enabled_(),0);
        // A connected Gear companion also needs OFF frames to publish native
        // submesh visibility again. Skipping them leaves previously hidden
        // holster/pouch instances hidden until an unrelated game refresh.

        const auto handle=reinterpret_cast<const void *>(self->base_+player_handle_rva);
        const auto generation=read<std::uint32_t>(handle,8);
        if(self->observed_generation_.load(std::memory_order_relaxed)!=generation)
            self->observed_generation_.store(generation,std::memory_order_relaxed);
        if(!generation||read<std::uint32_t>(source,0x250)!=generation)return;
        const auto indirect=read<const void *>(handle,0);
        if(!address(indirect))return;
        const auto player=read<const void *>(indirect,8);
        bool paired=false,shoe_assets=false;
        body_gear_visibility::apply(source,frame,player,generation,self->base_+player_vtable_rva,hidden,self->alternate(),&paired,main_frame && (self->gear_mask_||self->gear_enabled_),self->shoes(),&shoe_assets);
        if(shoe_assets && self->shoe_generation_.load(std::memory_order_relaxed)!=generation)
            self->shoe_generation_.store(generation,std::memory_order_relaxed);
        if(paired && self->paired_generation_.load(std::memory_order_relaxed)!=generation)
            self->paired_generation_.store(generation,std::memory_order_relaxed);
        if(main_frame&&self->requested()&&extend_range(source,detail,player,generation,self->base_+player_vtable_rva))
            self->applied_.fetch_add(1,std::memory_order_relaxed);
    }
    Copy original_=nullptr;
    using GearEnabled = bool (*)();
    GearEnabled gear_enabled_ = nullptr;
    using GearMask=std::uint32_t (*)();
    GearMask gear_mask_=nullptr;
    std::uintptr_t base_=0;
    std::atomic<bool> enabled_{false},ready_{false};
    bool attempted_=false;
    const char *error_="Chloe model detail has not initialized.";
    std::atomic<std::uint64_t> applied_{0};
    static inline std::atomic<Runtime *> instance_{nullptr};
};
}
