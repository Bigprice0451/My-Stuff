#pragma once

#include "native_photo_camera.hpp"
#include <algorithm>
#include <limits>

namespace native_sun
{
// Exact supported tll.exe only; host SHA verification is mandatory. This
// adapter changes Photo Mode's own controls. The original Photo update builds
// direction and publishes it through the native photo-mode property layer.
// See NATIVE-PHOTO-SUN.md. No render-thread, shader, or world-light writes.
namespace layout
{
inline constexpr std::uintptr_t yaw = 0x3EC2628;
inline constexpr std::uintptr_t pitch = 0x3EC263C;
inline constexpr std::uintptr_t modified = 0x3EC2650;
inline constexpr std::uintptr_t original_direction = 0x3EC2660;
inline constexpr std::uintptr_t edited_direction = 0x3EC2670;
struct Guard { std::uintptr_t rva; std::array<std::uint8_t,64> bytes; std::size_t size; };
inline constexpr Guard guards[] = {
    {0xC1D5CC,{0xC5,0xFA,0x10,0x83,0x04,0x06,0x00,0x00,0xC5,0xFA,0x10,0x93,0x08,0x06,0x00,0x00,0xC5,0xFA,0x58,0xC8,0xC5,0xCA,0x5F,0xD9,0xC5,0xEA,0x58,0xD2,0xC5,0xE2,0x5D,0xC2,0xC5,0xFA,0x11,0x05,0x38,0x50,0x2A,0x03},40},
    {0xC1D721,{0xC5,0xF8,0x57,0xC0,0xC5,0xCA,0x5F,0xC8,0xC5,0xF2,0x5D,0x15,0x1F,0xC3,0xFC,0x01,0xC5,0xFA,0x11,0x15,0x07,0x4F,0x2A,0x03},24},
    {0xC156F5,{0xC5,0xFA,0x10,0x1D,0x3F,0xCF,0x2A,0x03,0xC5,0xFA,0x10,0x15,0x23,0xCF,0x2A,0x03,0x48,0x8D,0x54,0x24,0x60,0xE8,0x51,0x7A,0x00,0x00,0xC5,0xF8,0x10,0x00,0xC5,0xF8,0x11,0x05,0x55,0xCF,0x2A,0x03},38},
    {0xC291D1,{0x44,0x38,0x3D,0x78,0x94,0x29,0x03},7},
    {0xC2929F,{0x4C,0x8D,0x05,0x5A,0x41,0xBC,0x02},7},
    {0xC2937F,{0x4C,0x8D,0x05,0x7E,0x40,0xBC,0x02},7},
    {0xC296A0,{0x4C,0x8D,0x05,0x61,0x3D,0xBC,0x02},7},
    {0xC19909,{0xC4,0xE2,0x79,0x18,0x15,0xF6,0x3A,0xBD,0x02,0xC4,0xE2,0x79,0x18,0x0D,0xE9,0x3A,0xBD,0x02,0xC4,0xE2,0x79,0x18,0x05,0xDC,0x3A,0xBD,0x02,0xC5,0xF8,0x15,0xC2,0xC5,0xF8,0x15,0xC1,0xC5,0xF8,0x11,0x05,0x2C,0x8D,0x2A,0x03},43},
    {0xC1ADBA,{0x4C,0x89,0x79,0x2C,0x44,0x89,0x79,0x34,0xC6,0x41,0x3C,0x01,0x8B,0x41,0x28,0x89,0x41,0x38,0xC6,0x41,0x3D,0x01},22},
    {0xC1D320,{0x40,0x53,0x48,0x83,0xEC,0x30,0xC5,0xF8,0x10,0x81,0xE0,0x01,0x00,0x00,0xC5,0xF8,0x11,0x81,0xF0,0x01,0x00,0x00,0xC5,0xF8,0x10,0x89,0xE0,0x01,0x00,0x00,0x48,0x8B,0xD9,0x48,0x8D,0x54,0x24,0x40,0x48,0x8D,0x4C,0x24,0x20,0xC5,0xF8,0x11,0x4C,0x24,0x20,0xE8,0xCA,0xFE,0xFF,0xFF},54},
    {0xC1D160,{0x40,0x53,0x48,0x83,0xEC,0x60,0xC5,0xF8,0x29,0x74,0x24,0x50,0x48,0x8B,0xDA},15},
};
}

using Direction = std::array<float,4>;
using SmoothValue = native_photo_camera::SmoothValue;
enum class Status { unavailable, ready, pending, applied, reset, write_blocked };
struct Snapshot
{
    bool available=false, enabled=false;
    std::uint64_t epoch=0;
    float yaw_degrees=0, pitch_degrees=0;
    float minimum_yaw=0, maximum_yaw=0, minimum_pitch=0, maximum_pitch=90;
    Status status=Status::unavailable;
};

// Matches C1D220's normalized XYZ -> azimuth/altitude convention. Native
// direction points away from the sun, so altitude = asin(-direction.y).
inline bool direction_angles(const Direction &direction,float &yaw,float &pitch)
{
    double length_squared=0;
    for (float value:direction) if (!std::isfinite(value)) return false;
    for (unsigned i=0;i<3;++i) length_squared+=double(direction[i])*direction[i];
    if (length_squared<1e-12 || length_squared>1e12) return false;
    const double length=std::sqrt(length_squared);
    constexpr double degrees=180.0/3.14159265358979323846;
    yaw=static_cast<float>(std::atan2(direction[0],direction[2])*degrees);
    pitch=static_cast<float>(std::asin(std::clamp(-double(direction[1])/length,-1.0,1.0))*degrees);
    return std::isfinite(yaw) && std::isfinite(pitch);
}

class Runtime
{
public:
    Runtime()=default;
    Runtime(const Runtime &)=delete;
    Runtime &operator=(const Runtime &)=delete;

    // Initialize before hooks start; no concurrent initialize/shutdown.
    bool initialize(std::uintptr_t base,std::size_t size,bool host_hash_verified)
    {
        base_=0;
        invalidate();
        if (!camera_.initialize(base,size,host_hash_verified)) return false;
        for (const auto &guard:layout::guards)
        {
            std::array<std::uint8_t,64> bytes{};
            SIZE_T copied=0;
            if (!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(base+guard.rva),
                bytes.data(),guard.size,&copied) || copied!=guard.size ||
                std::memcmp(bytes.data(),guard.bytes.data(),guard.size)) return false;
        }
        base_=base;
        return true;
    }

    // Render/UI thread receives copies only. Request functions never touch
    // native state. Their epoch binds an input to the observed Photo session.
    Snapshot snapshot() const
    {
        AcquireSRWLockShared(&lock_);
        auto result=published_;
        if (pending_.valid)
        {
            result.yaw_degrees=pending_.yaw;
            result.pitch_degrees=pending_.pitch;
            result.status=Status::pending;
        }
        ReleaseSRWLockShared(&lock_);
        return result;
    }
    bool request_yaw(float value,std::uint64_t epoch) { return request(value,0,epoch,0); }
    bool request_pitch(float value,std::uint64_t epoch) { return request(0,value,epoch,1); }
    bool request_reset(std::uint64_t epoch) { return request(0,0,epoch,2); }

    // Call BOTH around the original native PhotoUpdate, on its game thread.
    // Before: commit pending controls. Original: builds direction and applies
    // the photo-mode property layer. After: publish final observed values.
    void synchronize_before_original()
    {
        Native state{};
        if (!sample(state)) { invalidate(); return; }
        AcquireSRWLockExclusive(&lock_);
        refresh_locked(state);
        const auto command=pending_;
        pending_={};
        if (command.valid && command.epoch==published_.epoch)
        {
            if (!writable_controls()) published_.status=Status::write_blocked;
            else
            {
                Native next=state;
                if (command.reset)
                {
                    float yaw=0,pitch=0;
                    direction_angles(state.original,yaw,pitch); // sample validated
                    next.yaw={yaw,yaw,yaw,0};
                    next.pitch={pitch,pitch,pitch,0};
                    next.edited=state.original;
                    next.modified=0; // publish exact original XYZ, without trig drift
                }
                else
                {
                    next.yaw.current=next.yaw.target=command.yaw;
                    next.pitch.current=next.pitch.target=command.pitch;
                    next.yaw.velocity=next.pitch.velocity=0;
                    next.modified=1;
                }
                store_controls(next,command.reset);
                owns_controls_=true;
                published_.status=command.reset ? Status::reset : Status::applied;
            }
        }
        ReleaseSRWLockExclusive(&lock_);
    }
    void synchronize_after_original()
    {
        Native state{};
        if (!sample(state)) { invalidate(); return; }
        AcquireSRWLockExclusive(&lock_);
        refresh_locked(state);
        ReleaseSRWLockExclusive(&lock_);
    }

    // EXIT ONLY, on the game thread before native OnDeactivate. Do not call on
    // Space playback: sunlight remains editable while the cutscene runs. The
    // original exit removes the native photo-mode property layer itself.
    bool release_before_photo_exit()
    {
        Native current{};
        const bool valid=sample(current);
        AcquireSRWLockExclusive(&lock_);
        bool result=true;
        if (owns_controls_)
        {
            result=valid && published_.available && same_context(current,entry_) && writable_controls();
            if (result) store_controls(entry_,true);
        }
        clear_locked();
        ReleaseSRWLockExclusive(&lock_);
        return result;
    }

    // Drops stale requests/publication only; never writes a departed scene.
    void invalidate()
    {
        AcquireSRWLockExclusive(&lock_);
        clear_locked();
        ReleaseSRWLockExclusive(&lock_);
    }

private:
    struct Native
    {
        native_photo_camera::Level level{};
        native_photo_camera::AssetReference config{};
        SmoothValue yaw{},pitch{};
        Direction original{},edited{};
        float minimum_yaw=0,maximum_yaw=0;
        std::uint8_t modified=0;
        bool operator==(const Native &) const = default;
    };
    struct Pending { bool valid=false,reset=false; std::uint64_t epoch=0; float yaw=0,pitch=0; };
    std::uintptr_t base_=0;
    native_photo_camera::Runtime camera_;
    mutable SRWLOCK lock_=SRWLOCK_INIT;
    Snapshot published_{};
    Pending pending_{};
    Native entry_{};
    bool owns_controls_=false;

    bool request(float yaw,float pitch,std::uint64_t epoch,unsigned operation)
    {
        AcquireSRWLockExclusive(&lock_);
        bool valid=published_.available && epoch==published_.epoch;
        Pending next=pending_;
        if (!next.valid)
            next={true,false,epoch,published_.yaw_degrees,published_.pitch_degrees};
        if (operation!=2) next.reset=false;
        if (operation==0) next.yaw=yaw;
        if (operation==1) next.pitch=pitch;
        if (operation==2)
        {
            next.reset=true;
            valid=valid && direction_angles(entry_.original,next.yaw,next.pitch);
        }
        else
            valid=valid && std::isfinite(next.yaw) && std::isfinite(next.pitch) &&
                next.yaw>=published_.minimum_yaw && next.yaw<=published_.maximum_yaw &&
                next.pitch>=published_.minimum_pitch && next.pitch<=published_.maximum_pitch;
        if (valid) pending_=next;
        ReleaseSRWLockExclusive(&lock_);
        return valid;
    }
    static bool same_context(const Native &a,const Native &b)
    {
        return a.level==b.level && a.config==b.config && a.original==b.original &&
            a.minimum_yaw==b.minimum_yaw && a.maximum_yaw==b.maximum_yaw;
    }
    void clear_locked()
    {
        if (published_.available && published_.epoch!=std::numeric_limits<std::uint64_t>::max())
            ++published_.epoch;
        const auto epoch=published_.epoch;
        published_={}; published_.epoch=epoch;
        pending_={}; entry_={}; owns_controls_=false;
    }
    void refresh_locked(const Native &state)
    {
        if (!published_.available || !same_context(state,entry_))
        {
            clear_locked();
            if (published_.epoch==std::numeric_limits<std::uint64_t>::max()) return;
            ++published_.epoch;
            entry_=state;
            published_.available=true;
            published_.status=Status::ready;
        }
        published_.enabled=state.modified!=0;
        published_.minimum_yaw=state.minimum_yaw;
        published_.maximum_yaw=state.maximum_yaw;
        if (state.modified)
        {
            published_.yaw_degrees=state.yaw.target;
            published_.pitch_degrees=state.pitch.target;
        }
        else direction_angles(state.original,published_.yaw_degrees,published_.pitch_degrees);
    }
    static bool finite(const SmoothValue &value)
    {
        return std::isfinite(value.current) && std::isfinite(value.target) &&
            std::isfinite(value.entry_default) && std::isfinite(value.velocity);
    }
    bool sample_once(Native &state) const
    {
        native_photo_camera::Snapshot camera{};
        std::uintptr_t vtable=0;
        if (!base_ || !camera_.read(camera) ||
            !native_photo::read(base_+native_photo_camera::layout::photo,vtable) ||
            vtable!=base_+0x2A044D0 ||
            !native_photo::read(base_+layout::yaw,state.yaw) ||
            !native_photo::read(base_+layout::pitch,state.pitch) ||
            !native_photo::read(base_+layout::modified,state.modified) || state.modified>1 ||
            !native_photo::read(base_+layout::original_direction,state.original) ||
            !native_photo::read(base_+layout::edited_direction,state.edited) ||
            !native_photo::read(camera.config.data+0x604,state.minimum_yaw) ||
            !native_photo::read(camera.config.data+0x608,state.maximum_yaw)) return false;
        state.level=camera.level; state.config=camera.config;
        state.minimum_yaw*=2; state.maximum_yaw*=2; // original float setter C1D5CC
        float yaw=0,pitch=0;
        return finite(state.yaw) && finite(state.pitch) &&
            direction_angles(state.original,yaw,pitch) &&
            std::all_of(state.edited.begin(),state.edited.end(),[](float v){return std::isfinite(v);}) &&
            std::isfinite(state.minimum_yaw) && std::isfinite(state.maximum_yaw) &&
            // Shipping config is +/-180.039993 before the native doubling,
            // yielding +/-360.079987. Keep those exact limits; this generous
            // two-revolution bound only rejects corrupt/unreasonable data.
            state.minimum_yaw>=-720 && state.maximum_yaw<=720 &&
            state.minimum_yaw<state.maximum_yaw;
    }
    bool sample(Native &out) const
    {
        Native first{},second{};
        if (!sample_once(first) || !sample_once(second) || first!=second) return false;
        out=second; return true;
    }
    bool writable_controls() const
    {
        constexpr auto length=layout::edited_direction+sizeof(Direction)-layout::yaw;
        const auto address=base_+layout::yaw;
        MEMORY_BASIC_INFORMATION page{};
        if (!VirtualQuery(reinterpret_cast<void *>(address),&page,sizeof(page)) ||
            page.State!=MEM_COMMIT || (page.Protect&(PAGE_GUARD|PAGE_NOACCESS)) ||
            address+length>reinterpret_cast<std::uintptr_t>(page.BaseAddress)+page.RegionSize) return false;
        const auto protection=page.Protect&0xFF;
        return protection==PAGE_READWRITE || protection==PAGE_WRITECOPY ||
            protection==PAGE_EXECUTE_READWRITE || protection==PAGE_EXECUTE_WRITECOPY;
    }
    void store_controls(const Native &value,bool restore_direction) const
    {
        // All fields share one permanently resident, preflighted Photo data
        // page. Native game thread is their sole writer during this operation.
        std::memcpy(reinterpret_cast<void *>(base_+layout::yaw),&value.yaw,sizeof(value.yaw));
        std::memcpy(reinterpret_cast<void *>(base_+layout::pitch),&value.pitch,sizeof(value.pitch));
        if (restore_direction)
            std::memcpy(reinterpret_cast<void *>(base_+layout::edited_direction),value.edited.data(),sizeof(Direction));
        *reinterpret_cast<volatile std::uint8_t *>(base_+layout::modified)=value.modified;
    }
};
}
