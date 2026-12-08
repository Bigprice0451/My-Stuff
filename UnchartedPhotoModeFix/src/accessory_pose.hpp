#pragma once
#include "cloth_pose_math.hpp"
#include "free_camera_math.hpp"
#include <span>

namespace accessory
{
using cloth_pose::Affine;
inline constexpr Affine identity{{1,0,0,0,0,1,0,0,0,0,1,0}};
struct Offset
{
    std::array<float,3> translation{},rotation{},pivot{};
    bool operator==(const Offset &) const = default;
};
inline bool offset_matrix(const Offset &offset,Affine &out)
{
    for(float value:offset.translation)if(!std::isfinite(value)||std::abs(value)>10)return false;
    for(float value:offset.rotation)if(!std::isfinite(value)||std::abs(value)>360)return false;
    for(float value:offset.pivot)if(!std::isfinite(value)||std::abs(value)>1)return false;
    free_camera::Quaternion q{0,0,0,1};
    for(unsigned axis=0;axis<3;++axis)
    {
        free_camera::Vec3 direction{};
        if(axis==0)direction.x=1;else if(axis==1)direction.y=1;else direction.z=1;
        q=free_camera::multiply(free_camera::from_axis_angle(direction,offset.rotation[axis]*.017453292519943295f),q);
    }
    body_pose::JointParams joint{};
    for(unsigned axis=0;axis<3;++axis){joint.values[axis]=1;joint.values[8+axis]=offset.translation[axis];}
    std::memcpy(joint.values+4,&q,sizeof(q));
    if(!cloth_pose::joint_affine(joint,out))return false;
    // Rotate around a chosen point in the head/chest anchor's local space.
    // Offset translation remains absolute: T(offset) * T(pivot) * R * T(-pivot).
    for(unsigned row=0;row<3;++row)
    {
        out.values[row*4+3]+=offset.pivot[row];
        for(unsigned column=0;column<3;++column)
            out.values[row*4+3]-=out.values[row*4+column]*offset.pivot[column];
    }
    return true;
}
// Mathematical matrices use column vectors. The engine's frame constants use
// row vectors. Skinning palettes use a third layout; never cast between them.
inline bool frame_affine(const std::array<float,16> &frame,Affine &out)
{
    for(float value:frame)if(!std::isfinite(value)||std::abs(value)>=100000)return false;
    if(std::abs(frame[3])+std::abs(frame[7])+std::abs(frame[11])+std::abs(frame[15]-1)>.001f)return false;
    for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)out.values[r*4+c]=frame[c*4+r];
    Affine inverse;
    return cloth_pose::relative_affine(out,identity,inverse);
}
inline std::array<float,16> frame_storage(const Affine &matrix)
{
    std::array<float,16> out{};out[15]=1;
    for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)out[c*4+r]=static_cast<float>(matrix.values[r*4+c]);
    return out;
}
struct Shape
{
    Affine captured_object{},inverse_anchor{},cloth_to_model{},root{};
    std::array<body_pose::JointParams,109> followers{};
    unsigned follower_count=0;
    bool capture(const Affine &object,const Affine &anchor,const Affine &frame,
                 std::span<const body_pose::JointParams> inputs,unsigned count)
    {
        Affine next_inverse_anchor,next_root;
        if(!count||count>inputs.size()||count>followers.size()||
           !cloth_pose::relative_affine(anchor,identity,next_inverse_anchor)||
           !cloth_pose::joint_affine(inputs[0],next_root))return false;
        for(unsigned i=0;i<count;++i)
        {Affine checked;if(!cloth_pose::joint_affine(inputs[i],checked))return false;}
        // A failed capture leaves the previous complete baseline untouched.
        inverse_anchor=next_inverse_anchor;root=next_root;
        captured_object=object;cloth_to_model=frame;follower_count=count;
        std::copy_n(inputs.begin(),count,followers.begin());return true;
    }
    bool transform(const Affine &object,const Affine &anchor,const Offset &offset,
                   std::span<body_pose::JointParams> inputs,std::array<float,16> &frame) const
    {
        if(!follower_count||inputs.size()<follower_count)return false;
        Affine adjustment,inverse_object;
        if(!offset_matrix(offset,adjustment)||!cloth_pose::relative_affine(object,identity,inverse_object))return false;
        const auto delta=cloth_pose::multiply(cloth_pose::multiply(cloth_pose::multiply(
            cloth_pose::multiply(inverse_object,anchor),adjustment),inverse_anchor),captured_object);
        auto root_input=inputs[0];
        if(!cloth_pose::affine_joint(cloth_pose::multiply(delta,root),root_input))return false;
        // All supported child rigs are flat under joint zero. One rigid root
        // delta and the captured follower locals match the GPU output delta.
        // Simulated input records and native padding remain caller-owned.
        for(unsigned i=1;i<follower_count;++i)
        {
            std::copy_n(followers[i].values,3,inputs[i].values);
            std::copy_n(followers[i].values+4,7,inputs[i].values+4);
        }
        inputs[0]=root_input;frame=frame_storage(cloth_pose::multiply(delta,cloth_to_model));
        return true;
    }
};
}
