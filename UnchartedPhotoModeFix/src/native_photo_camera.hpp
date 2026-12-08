#pragma once

#include "native_photo_freeze.hpp"
#include <array>
#include <cmath>
#include <cstring>

namespace native_photo_camera
{
// Exact tll.exe 1.4.21058 only. The host verifies SHA256 before initialize().
// See NATIVE-CAMERA-BOOKMARKS.md for the native readers, reset and clamp paths.
namespace layout
{
inline constexpr std::size_t image_size = 0x7047000;
inline constexpr std::uintptr_t level_manager = 0x3FE10C8;
inline constexpr std::uintptr_t photo = 0x3EC2480;
inline constexpr std::uintptr_t active = 0x3EC258C;
inline constexpr std::uintptr_t fov = 0x3EC2614;
inline constexpr std::uintptr_t projection_fov = 0x36732AC;
inline constexpr std::uintptr_t roll = 0x3EC25DC;
inline constexpr std::uintptr_t config_ref = 0x30716E8;
struct Guard { std::uintptr_t rva; std::array<std::uint8_t,24> bytes; std::size_t size; };
inline constexpr Guard guards[] = {
    {0x1DA356B,{0x48,0x8B,0x1D,0x56,0xDB,0x23,0x02,0x48,0x85,0xDB,0x74,0x59,
                0x48,0x8B,0x9B,0x70,0x01,0x00,0x00},19},
    {0x7EFA7B,{0xC5,0xFA,0x10,0x1D,0x91,0x2B,0x6D,0x03},8},
    {0xC1CDA3,{0x48,0x8D,0x0D,0x3E,0x49,0x45,0x02,0xE8,0x51,0x82,0x5B,0xFF},12},
    {0xC1CDCA,{0xC5,0xFA,0x10,0xA8,0xF8,0x05,0x00,0x00},8},
    {0xC1CE2E,{0xC5,0xEA,0x5F,0x98,0xF4,0x05,0x00,0x00},8},
    {0xC17425,{0x48,0x8D,0x15,0xB0,0xB1,0x2A,0x03},7},
    {0xC17473,{0x48,0x8D,0x0D,0x6E,0xB1,0x2A,0x03},7},
    {0xC17485,{0xC5,0xFA,0x59,0x0D,0x7F,0x17,0xFD,0x01},8},
    {0xC15D93,{0x80,0x3D,0x47,0xCC,0x2A,0x03,0x00,0x0F,0x85,0x4F,0x01,0x00,0x00},13},
    {0xC15DA0,{0x80,0x3D,0x5E,0xC7,0x2A,0x03,0x00,0x0F,0x84,0x42,0x01,0x00,0x00},13},
    {0xC15DAD,{0x80,0x3D,0x62,0xC7,0x2A,0x03,0x00,0x0F,0x84,0x35,0x01,0x00,0x00},13},
    {0xC15EDF,{0xC5,0xFA,0x10,0x05,0x2D,0xC7,0x2A,0x03,0xC5,0xFA,0x11,0x05,0xBD,0xD3,0xA5,0x02},16},
    {0x1945B10,{0xC5,0xFA,0x10,0x0D,0xE0,0xD7,0xD2,0x01,0xC5,0xF2,0x59,0x25,0x8C,0xD7,0xD2,0x01},16},
    {0x1C08617,{0xFF,0x90,0x00,0x02,0x00,0x00},6},
    {0x1C08A80,{0xE8,0x0B,0xD0,0xD3,0xFF},5},
};
}

struct SmoothValue
{
    float current=0, target=0, entry_default=0, velocity=0;
    bool operator==(const SmoothValue &) const = default;
};
struct AssetReference
{
    std::uintptr_t data=0, resource=0;
    std::uint32_t generation=0, name_id=0;
    bool operator==(const AssetReference &) const = default;
};
struct Level
{
    // Persist name only (optionally prefixed with "tll:level-set:"). Pointers,
    // stage and string ID are observation identities, never bookmark keys.
    std::array<char,256> name{};
    std::uintptr_t manager=0, set=0, name_pointer=0;
    std::uint32_t name_id=0;
    std::int32_t stage=-1;
    bool operator==(const Level &) const = default;
};
struct Snapshot
{
    Level level{};
    SmoothValue fov{}, roll{};
    AssetReference config{};
    float minimum_fov=0, maximum_fov=0;
    std::uint8_t limited=0, free_camera=0, free_fov=0;
    // Native projection ownership uses +85/+96, not clamp flags +84/+95.
    std::uint8_t camera_enabled=0, fov_enabled=0;
    float projection_fov=0;
    bool owns_projection() const { return !limited && camera_enabled && fov_enabled; }
    bool operator==(const Snapshot &) const = default;
};

inline float wrap_roll(float degrees)
{
    if (!std::isfinite(degrees)) return degrees;
    float result=std::fmod(degrees,360.0f);
    if (result>=180.0f) result-=360.0f;
    if (result< -180.0f) result+=360.0f;
    return result==0.0f ? 0.0f : result;
}

class Runtime
{
public:
    bool initialize(std::uintptr_t base,std::size_t image_size,bool host_hash_verified)
    {
        base_=0;
        if (!host_hash_verified || image_size!=layout::image_size || base<0x10000) return false;
        for (const auto &guard:layout::guards)
        {
            std::array<std::uint8_t,24> actual{};
            if (!read_bytes(base+guard.rva,actual.data(),guard.size) ||
                std::memcmp(actual.data(),guard.bytes.data(),guard.size)) return false;
        }
        base_=base;
        return true;
    }

    // Call on the native game update thread, after Photo Mode has updated.
    // Two identical reads reject torn/stale resource and level observations.
    bool read(Snapshot &out) const
    {
        Snapshot first{},second{};
        if (!base_ || !sample(first) || !sample(second) || first!=second) return false;
        out=second;
        return true;
    }

    bool same_context(const Snapshot &observed) const
    {
        Snapshot current{};
        return read(current) && context_matches(current,observed);
    }

    bool validate_restore_lens(const Snapshot &observed,float fov_degrees,float roll_degrees) const
    {
        if (!std::isfinite(fov_degrees) || !std::isfinite(roll_degrees)) return false;
        Snapshot current{};
        if (!read(current) || !context_matches(current,observed) || fov_degrees<observed.minimum_fov ||
            fov_degrees>observed.maximum_fov) return false;
        // A disabled native projection path cannot display a changed zoom.
        // Preserve its global override and reject the entire requested view.
        if (!current.owns_projection() && fov_degrees!=current.fov.current) return false;
        return writable(base_+layout::fov,sizeof(SmoothValue)) &&
               writable(base_+layout::roll,sizeof(SmoothValue)) &&
               (!current.owns_projection() || writable(base_+layout::projection_fov,sizeof(float)));
    }

    // No engine calls, hook installation, clock changes or remote writes.
    // The caller owns the game-update-thread transaction with manual pos/quat.
    // Only current, target and velocity change; native entry/reset defaults stay.
    bool restore_lens(const Snapshot &observed,float fov_degrees,float roll_degrees) const
    {
        if (!validate_restore_lens(observed,fov_degrees,roll_degrees)) return false;
        const auto apply=[](std::uintptr_t address,float value)
        {
            auto *fields=reinterpret_cast<volatile float *>(address);
            fields[0]=value;
            fields[1]=value;
            fields[3]=0.0f;
        };
        apply(base_+layout::fov,fov_degrees);
        apply(base_+layout::roll,wrap_roll(roll_degrees));
        // PhotoUpdate exported this scalar before the manual callback. Camera
        // blending reads it afterward; refresh it in this same transaction.
        // Native blend weights, entry defaults and exit restoration stay owned
        // by the game. No scalar store when native Photo does not own it.
        if (observed.owns_projection())
            *reinterpret_cast<volatile float *>(base_+layout::projection_fov)=fov_degrees;
        return true;
    }

private:
    std::uintptr_t base_=0;
    static bool context_matches(const Snapshot &current,const Snapshot &observed)
    {
        return current.level==observed.level && current.config==observed.config &&
            current.minimum_fov==observed.minimum_fov && current.maximum_fov==observed.maximum_fov &&
            current.fov.entry_default==observed.fov.entry_default &&
            current.roll.entry_default==observed.roll.entry_default &&
            current.limited==observed.limited && current.free_camera==observed.free_camera &&
            current.free_fov==observed.free_fov && current.camera_enabled==observed.camera_enabled &&
            current.fov_enabled==observed.fov_enabled;
    }
    static bool read_bytes(std::uintptr_t address,void *out,std::size_t size)
    {
        SIZE_T copied=0;
        return address>=0x10000 && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(address),
            out,size,&copied) && copied==size;
    }
    static bool writable(std::uintptr_t address,std::size_t size)
    {
        MEMORY_BASIC_INFORMATION page{};
        if (!VirtualQuery(reinterpret_cast<void *>(address),&page,sizeof(page)) || page.State!=MEM_COMMIT ||
            (page.Protect&(PAGE_GUARD|PAGE_NOACCESS)) || address+size<address ||
            address+size>reinterpret_cast<std::uintptr_t>(page.BaseAddress)+page.RegionSize) return false;
        const auto protection=page.Protect&0xFF;
        return protection==PAGE_READWRITE || protection==PAGE_WRITECOPY ||
               protection==PAGE_EXECUTE_READWRITE || protection==PAGE_EXECUTE_WRITECOPY;
    }
    static bool finite(const SmoothValue &value)
    {
        return std::isfinite(value.current) && std::isfinite(value.target) &&
               std::isfinite(value.entry_default) && std::isfinite(value.velocity);
    }
    bool sample(Snapshot &out) const
    {
        std::uint8_t active=0;
        if (!native_photo::read(base_+layout::active,active) || active!=1 ||
            !native_photo::read(base_+layout::level_manager,out.level.manager) ||
            !native_photo::read(out.level.manager+0x170,out.level.set) ||
            !native_photo::read(out.level.manager+0x178,out.level.stage) ||
            !native_photo::read(out.level.set,out.level.name_pointer) ||
            !native_photo::read(out.level.set+8,out.level.name_id) || !out.level.name_id) return false;
        bool terminated=false;
        for (std::size_t i=0;i<out.level.name.size();++i)
        {
            char ch=0;
            if (!native_photo::read(out.level.name_pointer+i,ch)) return false;
            if (!ch) { terminated=i>0; break; }
            // Native identifiers are ASCII, not user-facing localized labels.
            if (ch<0x21 || ch>0x7E) return false;
            out.level.name[i]=ch;
        }
        if (!terminated || !native_photo::read(base_+layout::fov,out.fov) ||
            !native_photo::read(base_+layout::roll,out.roll) || !finite(out.fov) || !finite(out.roll) ||
            out.fov.entry_default<=0 || out.fov.entry_default>=180 ||
            !native_photo::read(base_+layout::config_ref,out.config) || !out.config.data ||
            !out.config.resource || !out.config.name_id) return false;
        std::uint32_t generation=0;
        float configured_max=0;
        if (!native_photo::read(out.config.resource+0x58,generation) || generation!=out.config.generation ||
            !native_photo::read(out.config.data+0x5F4,out.minimum_fov) ||
            !native_photo::read(out.config.data+0x5F8,configured_max) ||
            !native_photo::read(base_+layout::photo+0x561,out.limited) || out.limited>1 ||
            !native_photo::read(base_+layout::photo+0x84,out.free_camera) || out.free_camera>1 ||
            !native_photo::read(base_+layout::photo+0x95,out.free_fov) || out.free_fov>1 ||
            !native_photo::read(base_+layout::photo+0x85,out.camera_enabled) || out.camera_enabled>1 ||
            !native_photo::read(base_+layout::photo+0x96,out.fov_enabled) || out.fov_enabled>1 ||
            !native_photo::read(base_+layout::projection_fov,out.projection_fov) ||
            !std::isfinite(out.projection_fov)) return false;
        out.maximum_fov=(!out.limited && out.free_camera && out.free_fov) ? configured_max : out.fov.entry_default;
        return std::isfinite(out.minimum_fov) && std::isfinite(configured_max) &&
            out.minimum_fov>0 && configured_max<180 && configured_max>=out.minimum_fov &&
            out.maximum_fov>=out.minimum_fov && out.maximum_fov<180;
    }
};
static_assert(sizeof(SmoothValue)==16 && sizeof(AssetReference)==24);
}
