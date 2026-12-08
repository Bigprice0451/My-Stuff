#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace action_camera
{
enum class View : unsigned { original, rear_quarter, opposite_rear_quarter };
enum class Activity : unsigned { none, lockpicking, ledge };
inline constexpr std::uint32_t ordinary_settings=0x081ECE4D, sri_den_settings=0x89092866;
inline constexpr std::uint32_t ledge_hang_settings=0xAA4641E2;
inline constexpr std::size_t settings_prefix_size=0x11C;
inline constexpr std::size_t vertical_input_speed=0x118;
inline constexpr unsigned default_ledge_vertical_percent=40;
inline constexpr std::size_t yaw_minimum=0x10C, yaw_maximum=0x110, world_space_yaw=0x114;
using Vector=std::array<float,4>;
struct Field { std::size_t offset; float value; };

// Measured from the user's September 10 Photo Mode reference, relative to the
// native ledge focus, not world coordinates. See NATIVE-LOCKPICK-CAMERA.md.
inline constexpr float ledge_radius=1.91240f, ledge_height=-2.79201f;
inline constexpr float ledge_target_height=-1.85735f, ledge_side=0.36318f;
inline constexpr float ledge_yaw=11.81967f;
inline float scalar(const std::byte *p,std::size_t offset)
{ float value;std::memcpy(&value,p+offset,4);return value; }
inline void number(std::byte *p,std::size_t offset,float value)
{ std::memcpy(p+offset,&value,4); }
inline bool is_lockpicking(std::uint32_t id)
{ return id==ordinary_settings||id==sri_den_settings; }
inline bool enabled(Activity activity,View view)
{
    return (activity==Activity::ledge||activity==Activity::lockpicking)&&
        (view==View::rear_quarter||view==View::opposite_rear_quarter);
}
inline bool unrestricted(const std::byte *p)
{
    return p&&p[world_space_yaw]==std::byte{0}&&
        scalar(p,yaw_minimum)==-180.f&&scalar(p,yaw_maximum)==180.f;
}

// Preserve native endpoints wherever they provide greater travel. The previous
// profile compressed vertical pan and inherited the old camera's arc parameter,
// so its advertised middle shot was not the actual starting view.
inline bool apply(std::byte *p,Activity activity,View view,unsigned vertical_percent=default_ledge_vertical_percent)
{
    if(!enabled(activity,view)||!unrestricted(p))return false;
    const float speed=scalar(p,vertical_input_speed);
    if(activity==Activity::ledge&&(!std::isfinite(speed)||speed<0.f||speed>1000.f||
        vertical_percent<10||vertical_percent>100))return false;
    // Validate every curve scalar before writing. Flags begin at 0xCC.
    for(std::size_t at=0x64;at<=0xC8;at+=4)
        if(!std::isfinite(scalar(p,at))||std::abs(scalar(p,at))>1000.f)return false;
    const bool ledge=activity==Activity::ledge;
    const std::array<Field,12> middle{{
        {0x84,ledge?ledge_radius:1.70f},{0x88,ledge?ledge_height:-1.05f},
        {0x8C,90.f},{0x90,0.10f},{0x94,0.75f},
        {0x98,ledge?ledge_target_height:-0.78f},{0x9C,-0.10f},
        {0xA0,90.f},{0xA4,0.10f},{0xA8,0.25f},
        {0x6C,90.f},{0xB4,90.f}}};
    for(const auto &field:middle)number(p,field.offset,field.value);
    number(p,0x68,std::min(scalar(p,0x68),ledge?-3.60f:-2.20f));
    number(p,0xB0,std::max(scalar(p,0xB0),2.15f));
    number(p,0x64,std::max(scalar(p,0x64),1.60f));
    number(p,0xAC,std::max(scalar(p,0xAC),1.60f));
    number(p,0x70,0.10f);number(p,0xB8,0.25f);
    // This field is consumed only by native vertical input integration. Curve
    // extent, initial arc, horizontal input and automatic alignment are unchanged.
    if(ledge)number(p,vertical_input_speed,speed*(vertical_percent/100.f));
    return true;
}

// Rotate a COPY of native horizontal orbit direction. Never overwrite its input
// accumulator, auto-alignment target or yaw limits. Every degree of pan remains
// available, and normal native recentering returns to the selected rear view.
inline bool orbit(const Vector &native,Activity activity,View view,Vector &out)
{
    if(!enabled(activity,view))return false;
    for(float value:native)if(!std::isfinite(value))return false;
    if(std::abs(native[1])>0.01f||std::abs(native[0]*native[0]+native[2]*native[2]-1.f)>0.01f)return false;
    const float degrees=activity==Activity::ledge?ledge_yaw:45.f;
    const float angle=(view==View::opposite_rear_quarter?degrees:-degrees)*0.017453292519943295f;
    const float c=std::cos(angle),s=std::sin(angle);
    out={c*native[0]+s*native[2],native[1],-s*native[0]+c*native[2],native[3]};
    return true;
}
inline void offset_target(Vector &target,const Vector &back,Activity activity,View view)
{
    if(activity!=Activity::ledge)return;
    const float side=view==View::opposite_rear_quarter?ledge_side:-ledge_side;
    target[0]+=side*back[2];target[2]-=side*back[0];
}
}
