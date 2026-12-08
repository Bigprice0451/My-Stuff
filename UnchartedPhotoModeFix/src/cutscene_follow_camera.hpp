#pragma once
#include "cinematic_state.hpp"
#include "interaction_camera.hpp"
#include "free_camera_math.hpp"
#include "pelvis_snapshot.hpp"

namespace cutscene_follow_camera
{
using interaction_camera::field;
// Native published pelvis/world-cache contract shared with LEDGE-HIP-FOLLOW.md.
// Reads are bounded and generation checked. Never solve/pose/pause an actor.
template<class Reader> bool pose(Reader &read,std::uintptr_t base,std::array<float,8> &out)
{
    const auto cinematic=cinematic_state::read_active(base,read);
    if(!cinematic||!*cinematic)return false;
    std::uint8_t photo=1;std::uintptr_t handle=0,player=0;
    std::uint32_t generation=0,actual=0;
    if(!read(base+0x3EC258C,&photo,1)||photo||!read(base+0x3EEBE80,&handle,8)||!read(base+0x3EEBE88,&generation,4)||!generation||
       !field(read,handle,8,player)||!field(read,player,0xBC,actual)||actual!=generation)return false;
    std::array<float,4> pelvis{},orientation{};
    if(!pelvis_snapshot::read(read,player,base,pelvis,&orientation))return false;
    for(float value:pelvis)if(!std::isfinite(value)||std::abs(value)>100000)return false;
    double norm=0;
    for(float value:orientation){if(!std::isfinite(value))return false;norm+=double(value)*value;}
    if(norm<.25||norm>4)return false;
    using namespace free_camera;
    const auto hips=normalized(Quaternion{orientation[0],orientation[1],orientation[2],orientation[3]});
    // Original 4B0F5DE3 pelvis bind axes: character forward=-local Y,
    // right=-local X, up=-local Z (CAMERA-SHORTCUT.md records provenance).
    // The full animated orientation carries the offset through turns/leans,
    // including cutscene motion that leaves the actor root unchanged.
    const auto forward=rotate(hips,{0,-1,0});
    const auto right=rotate(hips,{-1,0,0});
    const auto up=rotate(hips,{0,0,-1});
    const Vec3 target=Vec3{pelvis[0],pelvis[1],pelvis[2]}+forward*-.08f;
    const Vec3 eye=target+right*.45f+forward*-1.10f+up*-.16f;
    const auto direction=normalized(Vec3{target.x-eye.x,target.y-eye.y,target.z-eye.z});
    const auto rotation=multiply(from_axis_angle({0,1,0},std::atan2(direction.x,direction.z)),
        from_axis_angle({1,0,0},-std::asin(std::clamp(direction.y,-1.f,1.f))));
    std::uintptr_t confirmed=0;
    if(!read(base+0x3EEBE80,&confirmed,8)||confirmed!=handle||!field(read,handle,8,confirmed)||confirmed!=player||
       !field(read,player,0xBC,actual)||actual!=generation)return false;
    out={eye.x,eye.y,eye.z,1,rotation.x,rotation.y,rotation.z,rotation.w};return true;
}
}
