#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace camera_outfit
{
// The outfit switch excludes this Chapter 2 sari/no-scarf actor. Western
// Chloe and other valid player resources retain the user's camera choices.
inline constexpr std::uint32_t sari_chloe_type=0x1AF14BC6;
inline constexpr std::uint32_t western_chloe_type=0x3F334972;
inline constexpr std::uintptr_t player_vtable_rva=0x2A4BFE8;
inline constexpr std::uintptr_t player_handle_rva=0x3EEBE80;

template<class T> T field(const void *object,std::size_t offset) noexcept
{
    T value{};
    std::memcpy(&value,static_cast<const std::byte *>(object)+offset,sizeof(value));
    return value;
}

// Called only inside a native camera callback. Controller +108/+110 is not
// reliably populated when some camera settings are copied, particularly Zoom.
// Use the engine's current player handle instead, validating its generation and
// exact actor resource each time. Never cache the actor across callbacks.
inline bool allows_custom_camera(const void *camera,std::uintptr_t image,
                                 bool use_original_for_other_outfits) noexcept
{
    if(!use_original_for_other_outfits)return true;
    if(!camera||field<std::uint32_t>(camera,0x128)!=0)return false;
    const auto *current=reinterpret_cast<const void *>(image+player_handle_rva);
    const auto handle=field<const void *>(current,0);
    const auto generation=field<std::uint32_t>(current,8);
    if(!handle||!generation)return false;
    const auto player=field<const void *>(handle,8);
    if(!player||field<std::uint32_t>(player,0xBC)!=generation||
       field<std::uintptr_t>(player,0)!=image+player_vtable_rva)return false;
    const auto type=field<std::uint32_t>(player,0x170);
    return type!=0&&type!=sari_chloe_type;
}
}
