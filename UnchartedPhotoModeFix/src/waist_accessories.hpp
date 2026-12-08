#pragma once
#include <array>
#include <cstdint>

namespace waist_accessories
{
// Version 1 cross-addon bit assignments. Append new bits; never repurpose one.
using Mask=std::uint32_t;
inline constexpr Mask pouch=1u<<0,holster=1u<<1,rope_coil=1u<<2,
    grappling_hook=1u<<3,flashlight=1u<<4,piton=1u<<5;
inline constexpr Mask all=pouch|holster|rope_coil|grappling_hook|flashlight|piton;
struct Item {Mask bit;const char *label;const wchar_t *key;};
inline constexpr std::array items={
    Item{pouch,"Hide pouch",L"HidePouch"},
    Item{holster,"Hide pistol holster",L"HidePistolHolster"},
    Item{rope_coil,"Hide rope coil",L"HideRopeCoil"},
    Item{grappling_hook,"Hide grappling hook",L"HideGrapplingHook"},
    Item{flashlight,"Hide flashlight",L"HideFlashlight"},
    Item{piton,"Hide piton",L"HidePiton"}};
constexpr Mask effective(bool master,Mask individual){return master?all:individual&all;}
}
