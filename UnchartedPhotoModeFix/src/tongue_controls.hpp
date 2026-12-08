#pragma once
#include "tongue_rig.generated.hpp"
#include "expression_pose_data.hpp"
#include <algorithm>
#include <array>
#include <span>

namespace tongue
{
using V=free_camera::Vec3;
using Q=free_camera::Quaternion;
using Angles=std::array<std::array<float,3>,5>;
struct Controls {Angles angles{};float extension_mm=0;bool operator==(const Controls &)const=default;};
inline Q inverse(Q q){return {-q.x,-q.y,-q.z,q.w};}
inline Q product(Q a,Q b){return free_camera::normalized(free_camera::multiply(a,b));}
inline V subtract(V a,V b){return a+b*-1.f;}
inline bool valid(const Angles &angles)
{
    // Representation bound only. Anatomical limits belong to the UI and can
    // be disabled independently, just like the existing body controls.
    for(const auto &bone:angles)for(float value:bone)
        if(!std::isfinite(value)||std::abs(value)>360000.f)return false;
    return true;
}
inline bool zero(const Angles &angles)
{for(const auto &bone:angles)for(float value:bone)if(value!=0.f)return false;return true;}

struct Frame {V side,up,forward;};
inline bool frame(V start,V end,V side,Frame &out)
{
    const V chord=subtract(end,start);
    if(free_camera::dot(chord,chord)<1e-10f)return false;
    const V forward=free_camera::normalized(chord);
    side=subtract(side,forward*free_camera::dot(side,forward));
    if(free_camera::dot(side,side)<1e-8f)return false;
    side=free_camera::normalized(side);
    out={side,free_camera::cross(forward,side),forward};return true;
}
// Quaternion of a proper column-basis frame. Largest-diagonal branches also
// handle a 180-degree curl; never silently replace a singular chord by identity.
inline Q quaternion(const Frame &f)
{
    const float m[3][3]={{f.side.x,f.up.x,f.forward.x},{f.side.y,f.up.y,f.forward.y},{f.side.z,f.up.z,f.forward.z}};
    Q q{};const float trace=m[0][0]+m[1][1]+m[2][2];
    if(trace>0)
    {const float s=2*std::sqrt(trace+1);q={(m[2][1]-m[1][2])/s,(m[0][2]-m[2][0])/s,(m[1][0]-m[0][1])/s,s/4};}
    else
    {
        const unsigned i=m[0][0]>m[1][1]?(m[0][0]>m[2][2]?0:2):(m[1][1]>m[2][2]?1:2);
        const unsigned j=(i+1)%3,k=(i+2)%3;
        const float s=2*std::sqrt(1+m[i][i]-m[j][j]-m[k][k]);
        std::array<float,4> v{};v[i]=s/4;v[j]=(m[j][i]+m[i][j])/s;v[k]=(m[k][i]+m[i][k])/s;v[3]=(m[k][j]-m[j][k])/s;
        q={v[0],v[1],v[2],v[3]};
    }
    return free_camera::normalized(q);
}
struct Prepared {std::array<Q,3> delta{};V extension{};bool changed=false,rotated=false;};
inline bool prepare(const Angles &angles,Prepared &out,float extension_mm=0)
{
    if(!valid(angles)||!std::isfinite(extension_mm)||extension_mm<0||extension_mm>100)return false;
    Prepared result;result.delta.fill({0,0,0,1});result.rotated=!zero(angles);
    result.extension=free_camera::rotate(rig::source_to_native_jaw,{0,0,extension_mm*.001f});
    result.changed=result.rotated||extension_mm!=0;
    if(!result.rotated){out=result;return true;}
    std::array<V,6> points{};std::array<Q,5> rotations{};Q parent{0,0,0,1};
    points[0]=rig::bones[0].center;
    constexpr float radians=3.14159265358979323846f/180.f;
    for(unsigned bone=0;bone<5;++bone)
    {
        if(bone)points[bone]=points[bone-1]+free_camera::rotate(parent,subtract(rig::bones[bone].center,rig::bones[bone-1].center));
        Q euler{0,0,0,1};
        for(unsigned axis:std::array<unsigned,3>{2,1,0})
        {
            V direction{};if(axis==0)direction.x=1;else if(axis==1)direction.y=1;else direction.z=1;
            euler=product(free_camera::from_axis_angle(direction,std::remainder(angles[bone][axis],360.f)*radians),euler);
        }
        const Q orientation=rig::bones[bone].orientation;
        parent=product(parent,product(product(orientation,euler),inverse(orientation)));
        rotations[bone]=parent;
    }
    points[5]=points[4]+free_camera::rotate(parent,subtract(rig::endpoint,rig::bones[4].center));
    const Q registration=rig::source_to_native_jaw;
    for(unsigned segment=0;segment<3;++segment)
    {
        const unsigned start=2*segment,end=std::min(start+2,5u);
        Frame before{},after{};
        if(!frame(rig::bones[start].center,end==5?rig::endpoint:rig::bones[end].center,{1,0,0},before)||
           !frame(points[start],points[end],free_camera::rotate(rotations[start],{1,0,0}),after))return false;
        const Q delta=product(quaternion(after),inverse(quaternion(before)));
        result.delta[segment]=product(product(registration,delta),inverse(registration));
    }
    out=result;return true;
}

// Add the five-control motion to the CURRENT expression. All three native
// scales and padding remain byte-exact. Extension translates only the tongue
// root in the jaw frame; its descendants follow without changing bone lengths.
// Caller passes its private complete segment workspace after expression edits.
inline bool apply(std::span<body_pose::JointParams> workspace,unsigned segment,const Prepared &prepared)
{
    if(!expression_pose::facial_segment(segment)||workspace.size()!=expression_pose::layout::segments[segment].named_count)return false;
    if(segment==3&&prepared.changed&&!expression_pose::validate_joint_input(workspace[1]))return false;
    std::array<Q,3> local{};
    if(segment==3&&prepared.rotated)
    {
        Q current{0,0,0,1},previous_desired{0,0,0,1};
        for(unsigned index=0;index<3;++index)
        {
            const auto &joint=workspace[index+1];
            if(!expression_pose::validate_joint_input(joint))return false;
            const auto *v=joint.values;
            current=product(current,{v[4],v[5],v[6],v[7]});
            const Q desired=product(prepared.delta[index],current);
            local[index]=product(inverse(previous_desired),desired);previous_desired=desired;
        }
    }
    bool changed=false;
    if(segment==3&&prepared.rotated)
        for(unsigned index=0;index<3;++index)
        {std::memcpy(workspace[index+1].values+4,&local[index],sizeof(Q));changed=true;}
    if(segment==3&&(prepared.extension.x!=0||prepared.extension.y!=0||prepared.extension.z!=0))
    {
        workspace[1].values[8]+=prepared.extension.x;
        workspace[1].values[9]+=prepared.extension.y;
        workspace[1].values[10]+=prepared.extension.z;changed=true;
    }
    return changed;
}
}
