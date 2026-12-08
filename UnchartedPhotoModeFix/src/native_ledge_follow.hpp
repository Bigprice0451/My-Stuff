#pragma once
#include "lockpick_camera_profile.hpp"
#include "pelvis_snapshot.hpp"

namespace action_camera::ledge_follow
{
// Translate the shared eye/target focus, never the user's orbit or pitch. At the
// default arc the target moves 60% toward the animated pelvis; a bounded lift
// keeps a mantle from dragging the close camera sharply through the scenery.
inline constexpr float strength=.60f, maximum_shift=1.25f;
inline constexpr float high_focus_start=.25f, high_focus_full=.85f;
inline constexpr float maximum_downward_shift=2.25f;
// The Edge controller separately damps its ledge anchor before focus evaluation.
// Accelerate only its downward component, with the native elapsed time intact.
inline float downward_rate(const Vector &current,const Vector &target,float delta,float rate)
{
    if(!std::isfinite(delta)||delta<=0||delta>.25f||!std::isfinite(rate)||rate<=0||rate>60.f)return rate;
    for(unsigned i=0;i<4;++i)
        if(!std::isfinite(current[i])||!std::isfinite(target[i]))return rate;
    const float drop=current[1]-target[1];
    if(drop<=.05f||drop>6.f)return rate;
    const float t=std::clamp((drop-.05f)/.30f,0.f,1.f);
    return rate*(1.f+2.f*t*t*(3.f-2.f*t));
}
inline bool adjust(Vector &focus,const Vector &pelvis)
{
    for(unsigned i=0;i<3;++i)
        if(!std::isfinite(focus[i])||!std::isfinite(pelvis[i])||
            std::abs(focus[i])>100000.f||std::abs(pelvis[i])>100000.f)return false;
    const float dx=focus[0]-pelvis[0],dz=focus[2]-pelvis[2];
    if(dx*dx+dz*dz>16.f||std::abs(focus[1]-pelvis[1])>6.f)return false;
    const float error=pelvis[1]-ledge_target_height-focus[1];
    // Both braced and unsupported hangs use CameraControlEdge in the observed
    // game, so a controller ID cannot distinguish them. Correct the actual
    // framing error: retain the accepted 60% follow around the hips, but remove
    // more of a high/hand-level anchor while it settles after a hanging change.
    // Smoothstep avoids a gain discontinuity, never integrates per evaluation,
    // and leaves manual arc/yaw, native collision and camera blending alone.
    const float t=std::clamp((-error-high_focus_start)/(high_focus_full-high_focus_start),0.f,1.f);
    const float gain=strength+(1.f-strength)*t*t*(3.f-2.f*t);
    const float shift=std::clamp(error*gain,-maximum_downward_shift,maximum_shift);
    focus[1]+=shift;
    return true;
}

template<class T> inline T field(const void *object,std::size_t offset)
{T value{};std::memcpy(&value,static_cast<const std::byte *>(object)+offset,sizeof(value));return value;}
inline const void *pointer(const void *object,std::size_t offset)
{return field<const void *>(object,offset);}

inline bool hanging_forward(const void *camera,std::uintptr_t image,Vector &out)
{
    if(field<std::uint32_t>(camera,0x128)!=0)return false;
    const auto handle=pointer(camera,0x108);
    const auto generation=field<std::uint32_t>(camera,0x110);
    if(!handle||!generation)return false;
    const auto player=pointer(handle,8);
    if(!player||field<std::uint32_t>(player,0xBC)!=generation||
       field<std::uintptr_t>(player,0)!=image+0x2A4BFE8||
       field<std::uint32_t>(player,0x170)!=0x3F334972)return false;
    const auto machine=pointer(player,0xC0);
    const auto state=machine?pointer(machine,0):nullptr;
    const auto descriptor=state?pointer(state,0x10):nullptr;
    if(!descriptor||field<std::uint32_t>(descriptor,0x18)!=0xD69DCC37)return false;
    const auto animation=pointer(player,0x1A0);
    const auto data=animation?pointer(animation,0x20):nullptr;
    if(!data)return false;
    // Same published object-to-world basis as the camera exporter. No bone
    // solve, root mutation or per-candidate animation inventory walk.
    out=field<Vector>(data,0x1E0);
    return true;
}

// Called only inside the native focus evaluator, which owns this controller,
// its generation-checked player and the player's animation/locator inventory.
// Read only an already-published world joint. Never force an animation solve,
// retain actor pointers between callbacks or query the Windows heap per frame.
// Exact native layout/signature evidence is in LEDGE-HIP-FOLLOW.md.
inline bool published_pelvis(const void *camera,std::uintptr_t image,Vector &out)
{
    if(field<std::uint32_t>(camera,0x128)!=0)return false;
    const auto indirect=pointer(camera,0x108);
    const auto generation=field<std::uint32_t>(camera,0x110);
    if(!indirect||!generation)return false;
    const auto player=pointer(indirect,8);
    if(!player||field<std::uint32_t>(player,0xBC)!=generation||
        field<std::uintptr_t>(player,0)!=image+0x2A4BFE8||
        field<std::uint32_t>(player,0x170)!=0x3F334972)return false;
    auto reader=[](std::uintptr_t at,void *to,std::size_t size){std::memcpy(to,reinterpret_cast<const void *>(at),size);return true;};
    return pelvis_snapshot::read(reader,reinterpret_cast<std::uintptr_t>(player),image,out);
}
}
