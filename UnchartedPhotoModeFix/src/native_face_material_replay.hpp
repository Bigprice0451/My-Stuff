#pragma once

#include "native_face_capture.hpp"
#include "native_photo_freeze.hpp"
#include "native_face_render_guard.generated.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>

namespace native_face::render_copy
{
// FgData's embedded JointCache begins at +0x30. The complete reviewed scalar
// publisher (192FC10) and its synchronous wrinkle copy (1969E60) read only
// JointCache+0xC8 (hierarchy) and +0xF0 (float source). They store copied scalar
// values in native render-owned memory; neither retains this cache/source.
// See PlaybackResearch/NATIVE-FACE-MATERIAL-BOUNDARY.md for the full trace.
inline constexpr std::size_t cache_prefix_size=0xF8;
inline constexpr std::size_t scalar_count=74;
struct PrivateSource
{
    alignas(16) std::array<std::uint8_t,cache_prefix_size> cache{};
    alignas(16) std::array<float,scalar_count> scalars{};
    PrivateSource()=default;
    PrivateSource(const PrivateSource &)=delete;
    PrivateSource &operator=(const PrivateSource &)=delete;

    bool prepare(std::uintptr_t incoming,std::uintptr_t data,std::uintptr_t skeleton,
                 std::uintptr_t hierarchy,const std::array<float,control_inputs.size()> &saved)
    {
        if(data<0x10000 || data>std::numeric_limits<std::uintptr_t>::max()-0x128 ||
           incoming!=data+0x30 || !native_photo::read(incoming,cache))return false;
        std::uintptr_t source_skeleton=0,source_hierarchy=0,source=0;
        std::memcpy(&source_skeleton,cache.data()+0xC0,8);
        std::memcpy(&source_hierarchy,cache.data()+0xC8,8);
        std::memcpy(&source,cache.data()+0xF0,8);
        std::uint16_t count=0;
        if(source_skeleton!=skeleton || source_hierarchy!=hierarchy || source<0x10000 ||
           !native_photo::read(hierarchy+0x1E,count) || count!=scalar_count ||
           !native_photo::read(source,scalars))return false;
        // A frozen render update must not borrow a cache that changed owner or
        // backing storage across the copy. The host revalidates generation too.
        std::array<std::uintptr_t,2> identity{};
        std::uintptr_t after_source=0;
        if(!native_photo::read(incoming+0xC0,identity) || identity[0]!=skeleton || identity[1]!=hierarchy ||
           !native_photo::read(incoming+0xF0,after_source) || after_source!=source)return false;
        for(float value:saved)if(!std::isfinite(value)||std::abs(value)>100000)return false;
        for(std::size_t i=0;i<control_inputs.size();++i)scalars[control_inputs[i]]=saved[i];
        // Pupil 0, neck 17/18, and every procedural output 27..73 are copied
        // byte-exact. The shared native cache and all native pointers stay intact.
        const auto private_scalars=reinterpret_cast<std::uintptr_t>(scalars.data());
        std::memcpy(cache.data()+0xF0,&private_scalars,8);
        return true;
    }
};

inline bool verified_code(std::uintptr_t base)
{
    const auto exact=[base](std::uintptr_t rva,const auto &expected)
    {
        std::remove_cvref_t<decltype(expected)> observed{};
        return native_photo::read(base+rva,observed)&&observed==expected;
    };
    return exact(guard::scalar_copy_rva,guard::scalar_copy)&&
        exact(guard::wrinkle_copy_rva,guard::wrinkle_copy)&&exact(guard::caller_rva,guard::caller);
}
}
