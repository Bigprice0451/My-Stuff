#pragma once
#include "lockpick_camera_profile.hpp"

namespace action_camera
{
// Native no-cover pistol/rifle records, resolved from the shipped SID database.
// Cover, hanging, swimming, grenades and scoped views keep their authored camera.
inline constexpr std::array<std::uint32_t,6> standing_aim_settings{
    0x84C707A7,0x6BC7B6D7,0x384D79FD,0x8966048C,0x14A3C709,0xB5ABD4C4};
inline bool standing_aim(std::uint32_t id)
{return std::find(standing_aim_settings.begin(),standing_aim_settings.end(),id)!=standing_aim_settings.end();}

// Calibrated against the user's frozen rifle reference. Native zoom settings
// store positive left/back and signed up, in the aiming basis. The native
// shoulder switch mirrors left; its input, recoil and collision remain owned
// by the game. Apply once to a freshly copied native record, never cumulatively.
inline constexpr std::array<float,3> aim_offset_delta{0.07681047f,1.18834326f,-0.30209667f};
inline bool apply_aim_offset(std::byte *record)
{
    std::array<float,3> values{};
    for(unsigned i=0;i<3;++i)
    {
        const float original=scalar(record,i*4);
        if(!std::isfinite(original)||std::abs(original)>10.f)return false;
        values[i]=original+aim_offset_delta[i];
    }
    for(unsigned i=0;i<3;++i)number(record,i*4,values[i]);
    return true;
}
}
