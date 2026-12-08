#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "body_pose_data.hpp"
#include "free_camera_math.hpp"
#include "eye_gaze_math.hpp"
#include "pose_editor_rig.generated.hpp"
#include "pose_editor_rotation.hpp"
#include "hand_pose_presets.hpp"
#include "native_body_source.generated.hpp"

namespace pose_editor
{
using Vec3=free_camera::Vec3;
using Quat=free_camera::Quaternion;
using Matrix=eye_gaze::Matrix;
using Joints=std::array<body_pose::JointParams,body_pose::joint_count>;
inline constexpr std::size_t undo_capacity=120;
enum class Handle : std::uint8_t { left_hand,right_hand,left_foot,right_foot,left_elbow,right_elbow,left_knee,right_knee,
    left_thumb,left_index,left_middle,left_ring,left_pinky,right_thumb,right_index,right_middle,right_ring,right_pinky };
inline constexpr std::size_t limb_handle_count=8,tip_handle_end=limb_handle_count+rig::finger_chains.size(),
    handle_count=tip_handle_end+rig::joint_handles.size();
inline bool finger_handle(unsigned index)
{return index<handle_count&&(index<tip_handle_end?index>=limb_handle_count:rig::joint_handles[index-tip_handle_end].finger);}
inline constexpr std::array<const char *,8> handle_names{
    "Left hand (wrist)","Right hand (wrist)","Left foot (ankle)","Right foot (ankle)",
    "Left elbow bend","Right elbow bend","Left shin (knee)","Right shin (knee)"};
struct Session
{
    std::uint32_t epoch=0;
    int pose=-1;
    bool operator==(const Session &) const=default;
    bool valid() const { return epoch!=0 && pose>=0; }
};
struct SourceKey
{
    std::string id;
    std::array<std::uint8_t,32> joint_sha256{};
    bool operator==(const SourceKey &) const=default;
};
struct CommandToken { Session session{};std::uint64_t revision=0; };
struct DragToken { Session session{};std::uint64_t id=0; explicit operator bool() const { return id!=0; } };
struct HandleView
{
    Handle id{};const char *name="";Vec3 world{};bool locked=false;
    std::array<Vec3,4> limb{}; // Projection envelope for keeping controls off the edited limb.
    bool limited=false;
};
struct Snapshot
{
    bool available=false,dragging=false,modified=false;
    Session session{};
    std::uint64_t revision=0;
    std::size_t undo_depth=0;
    std::array<HandleView,handle_count> handles{};
    EditStatus edit_status=EditStatus::okay;
    std::uint16_t limited_input=std::numeric_limits<std::uint16_t>::max();
    std::uint8_t limited_axis=3;
    bool use_joint_limits=true;
    CommandToken token() const { return {session,revision}; }
};
// Status consumers do not need to solve/project every body and finger handle.
// The caller supplies the same workspace barrier as for snapshot().
struct StatusSnapshot
{
    bool available=false,dragging=false;
    Session session{};
    std::uint64_t revision=0;
    std::size_t undo_depth=0;
    EditStatus edit_status=EditStatus::okay;
    std::array<bool,2> hand_locked{};
    CommandToken token() const{return {session,revision};}
};
struct EditResult
{
    bool accepted=false,clamped=false;float target_residual_m=0;std::uint64_t revision=0;
    EditStatus status=EditStatus::okay;
    std::uint16_t limited_input=std::numeric_limits<std::uint16_t>::max();std::uint8_t limited_axis=3;
};
// Store all 70 owned records, not a sparse patch whose meaning could change
// after a library update. The exact source fingerprint must match on import.
struct Record
{
    SourceKey source;
    std::string name;
    bool custom=false;
    std::array<body_pose::JointParams,70> owned{};
    std::array<std::optional<Quat>,2> supplemental{};
    std::array<std::optional<float>,2> supplemental_scale{};
};

inline bool scalable_input(std::uint16_t input)
{ return std::find(rig::supplemental_inputs.begin(),rig::supplemental_inputs.end(),input)!=rig::supplemental_inputs.end(); }
// Positive, nonsingular uniform scale only. These are numerical engine bounds,
// independent of the optional anatomical rotation limits. One is DAZ's 100%.
inline bool valid_scale(float value) { return std::isfinite(value)&&value>=.01f&&value<=100.0f; }
inline bool uniform_scale(const body_pose::JointParams &p)
{ return valid_scale(p.values[0])&&p.values[0]==p.values[1]&&p.values[0]==p.values[2]; }
inline void scale(body_pose::JointParams &p,float value) { p.values[0]=p.values[1]=p.values[2]=value; }
struct ScaleView { bool available=false;float percent=0,minimum_percent=-99,maximum_percent=9900; };

inline bool finite(Vec3 v) { return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z); }
inline Vec3 subtract(Vec3 a,Vec3 b) { return a+b*-1.0f; }
inline float length(Vec3 a) { return std::sqrt(free_camera::dot(a,a)); }
inline Quat inverse(Quat q) { return {-q.x,-q.y,-q.z,q.w}; }
inline Quat rotation(const body_pose::JointParams &p) { return {p.values[4],p.values[5],p.values[6],p.values[7]}; }
inline void rotation(body_pose::JointParams &p,Quat q)
{
    q=free_camera::normalized(q);std::memcpy(p.values+4,&q,sizeof(q));
}
inline bool valid_quaternion(Quat q)
{
    const double n=double(q.x)*q.x+double(q.y)*q.y+double(q.z)*q.z+double(q.w)*q.w;
    return std::isfinite(n)&&std::abs(n-1.0)<.001;
}
// Session-only local finger rotations. A hand follows its wrist/root while
// its shape remains exact; no position, scale, wrist or arm is stored here.
struct HandPoseLocks
{
    std::array<bool,2> enabled{};
    std::array<std::array<Quat,19>,2> rotations{};
    template<class Visit>static void visit(unsigned hand,Visit &&visitor)
    {
        unsigned slot=0;
        for(unsigned finger=0;finger<5;++finger)
        {
            const auto &group=rig::finger_groups[hand*5+finger];
            for(unsigned joint=0;joint<group.count;++joint)visitor(group.inputs[joint],slot++);
        }
    }
    void capture(unsigned hand,const Joints &joints)
    {visit(hand,[&](auto input,auto slot){rotations[hand][slot]=rotation(joints[input]);});enabled[hand]=true;}
    void apply(Joints &joints)const
    {
        for(unsigned hand=0;hand<2;++hand)if(enabled[hand])
            visit(hand,[&](auto input,auto slot){std::memcpy(joints[input].values+4,&rotations[hand][slot],sizeof(Quat));});
    }
    bool matches(const Joints &joints)const
    {
        bool same=true;
        for(unsigned hand=0;hand<2;++hand)if(enabled[hand])
            visit(hand,[&](auto input,auto slot){same=same&&std::memcmp(joints[input].values+4,&rotations[hand][slot],sizeof(Quat))==0;});
        return same;
    }
};
inline bool valid_name(std::string_view value)
{
    if(value.empty()||value.size()>160||value.front()==' '||value.back()==' ')return false;
    return std::none_of(value.begin(),value.end(),[](unsigned char c){return c<32||c==127;});
}
inline bool make_source_key(std::string_view id,const body_pose::PoseDescriptor &source,SourceKey &out)
{
    if(!valid_name(id)||!source.joints)return false;
    SourceKey candidate;
    try{candidate.id=id;}catch(...){return false;}
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    bool okay=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(okay)okay=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    if(okay)okay=BCryptHashData(hash,reinterpret_cast<PUCHAR>(const_cast<body_pose::JointParams *>(source.joints)),
        static_cast<ULONG>(sizeof(body_pose::JointParams)*body_pose::joint_count),0)>=0;
    if(okay)okay=BCryptFinishHash(hash,candidate.joint_sha256.data(),static_cast<ULONG>(candidate.joint_sha256.size()),0)>=0;
    if(hash)BCryptDestroyHash(hash);
    if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
    if(okay)out=std::move(candidate);
    return okay;
}

struct Frame { Vec3 position{};Quat orientation{0,0,0,1};float terminal_scale=1; };
template<class Chain,std::size_t Capacity>
inline bool evaluate_chain(const Joints &joints,const Chain &chain,std::array<Frame,Capacity> &worlds)
{
    if(!chain.count||chain.count>worlds.size()||chain.count>chain.inputs.size())return false;
    Frame parent{};
    for(std::size_t i=0;i<chain.count;++i)
    {
        if(chain.inputs[i]>=joints.size())return false;
        const auto &p=joints[chain.inputs[i]];
        // Only the terminal pectoral control may scale. No limb lengths or
        // ancestor bases change, so the existing rigid IK contract is retained.
        // General or nonuniform hierarchy scaling needs a separate affine solver.
        const bool scaled_terminal=i+1==chain.count&&scalable_input(chain.inputs[i])&&uniform_scale(p);
        if((!scaled_terminal&&(p.values[0]!=1||p.values[1]!=1||p.values[2]!=1))||!valid_quaternion(rotation(p)))return false;
        const Vec3 local{p.values[8],p.values[9],p.values[10]};
        if(!finite(local))return false;
        worlds[i]={parent.position+free_camera::rotate(parent.orientation,local),
            free_camera::normalized(free_camera::multiply(parent.orientation,rotation(p))),p.values[0]};
        parent=worlds[i];
    }
    return true;
}
inline Quat shortest_arc(Vec3 from,Vec3 to)
{
    from=free_camera::normalized(from);to=free_camera::normalized(to);
    const auto d=std::clamp(free_camera::dot(from,to),-1.0f,1.0f);
    if(d<-.999999f)
    {
        const std::array<Vec3,3> axes{{{1,0,0},{0,1,0},{0,0,1}}};
        const auto axis=*std::min_element(axes.begin(),axes.end(),[&](Vec3 a,Vec3 b){
            return std::abs(free_camera::dot(from,a))<std::abs(free_camera::dot(from,b));});
        const auto normal=free_camera::normalized(free_camera::cross(from,axis));
        return {normal.x,normal.y,normal.z,0};
    }
    const auto axis=free_camera::cross(from,to);
    return free_camera::normalized(Quat{axis.x,axis.y,axis.z,1+d});
}
inline Vec3 world_point(const Matrix &root,Vec3 local)
{
    const auto p=eye_gaze::transform_point(root,{local.x,local.y,local.z});return {p.x,p.y,p.z};
}
inline bool local_point(const Matrix &root,Vec3 world,Vec3 &local)
{
    eye_gaze::Vec3 p{};
    if(!eye_gaze::inverse_point(root,{world.x,world.y,world.z},p))return false;
    local={p.x,p.y,p.z};return true;
}
// The product owns anatomical joints, not native input 0. Its editor copy
// contains the source bind root, while the game retains the animated root.
// Change the editor coordinate frame rather than a pose record: this keeps
// displayed handles and IK targets aligned without exporting a scene offset.
inline bool editor_root(const Matrix &object,const body_pose::JointParams &source,
                        const body_pose::JointParams &native,Matrix &out)
{
    Matrix from{},to{},inverse_source=eye_gaze::identity();
    if(!eye_gaze::local_matrix(source,from)||!eye_gaze::local_matrix(native,to))return false;
    eye_gaze::Vec3 origin{};
    if(!eye_gaze::inverse_point(from,{},origin))return false;
    for(unsigned i=0;i<3;++i)
    {
        eye_gaze::Vec3 axis{},point{};
        if(i==0)axis.x=1;else if(i==1)axis.y=1;else axis.z=1;
        if(!eye_gaze::inverse_point(from,axis,point))return false;
        inverse_source.values[i*4]=point.x-origin.x;
        inverse_source.values[i*4+1]=point.y-origin.y;
        inverse_source.values[i*4+2]=point.z-origin.z;
    }
    inverse_source.values[12]=origin.x;inverse_source.values[13]=origin.y;inverse_source.values[14]=origin.z;
    const auto candidate=eye_gaze::multiply(object,eye_gaze::multiply(to,inverse_source));
    Vec3 probe{};if(!local_point(candidate,world_point(candidate,{}),probe))return false;
    out=std::memcmp(&source,&native,sizeof(source))==0?object:candidate;return true;
}
// The gizmo supplies its actual camera ray and a plane frozen at mouse-down.
// Reject parallel/behind-camera intersections instead of jumping the handle.
inline bool ray_plane(Vec3 origin,Vec3 direction,Vec3 point,Vec3 normal,Vec3 &out)
{
    if(!finite(origin)||!finite(direction)||!finite(point)||!finite(normal))return false;
    direction=free_camera::normalized(direction);normal=free_camera::normalized(normal);
    const auto denominator=free_camera::dot(direction,normal);
    if(std::abs(denominator)<1e-5f)return false;
    const auto distance=free_camera::dot(subtract(point,origin),normal)/denominator;
    if(!std::isfinite(distance)||distance<0||distance>200)return false;
    out=origin+direction*distance;return finite(out);
}

inline LimitResult validate_rotation_change(const Joints &before,const Joints &after,const LimitProfile *profile=nullptr)
{
    for(const auto input:rig::control_inputs)
    {
        if(std::memcmp(before[input].values+4,after[input].values+4,sizeof(Quat))==0)continue;
        const auto control=effective_control(input,profile);
        if(!control)return {EditStatus::unsupported_joint,input,3};
        joint_rotation::Angles a{},b{};
        if(!joint_rotation::decode(*control,rotation(before[input]),a)||!joint_rotation::decode(*control,rotation(after[input]),b,&a))
            return {EditStatus::invalid_rotation,input,3};
        const auto result=joint_rotation::permits(*control,a,b);
        if(!result)return result;
    }
    return {};
}

inline Vec3 fingertip(const rig::FingerChain &chain,const std::array<Frame,16> &frames)
{
    const auto &end=frames[chain.count-1];
    return end.position+free_camera::rotate(end.orientation,{chain.tip[0],chain.tip[1],chain.tip[2]});
}

// Constrained CCD for one finger's three phalanges. Wrist, palm, metacarpal,
// every other finger and all nonrotation fields remain untouched. The target
// is a measured native mesh tip, independent of the viewport or game adapter.
inline EditResult solve_finger(Joints &joints,std::size_t finger,const Matrix &root,Vec3 world_target,bool use_limits,const LimitProfile *profile=nullptr)
{
    if(finger>=rig::finger_chains.size()||!finite(world_target))return {};
    const auto &chain=rig::finger_chains[finger];
    std::array<Frame,16> frames{};
    Vec3 target{};
    if(!evaluate_chain(joints,chain,frames)||!local_point(root,world_target,target))return {};
    // At kilometre scene coordinates, a float world/local round trip can be
    // larger than finger IK's tolerance. Grabbing the displayed point is an
    // exact no-op even there; never introduce an edit before the mouse moves.
    if(length(subtract(world_point(root,fingertip(chain,frames)),world_target))<1e-6f)return {true,false,0,0};
    const float initial=length(subtract(fingertip(chain,frames),target));
    if(!std::isfinite(initial)||initial>1000)return {};
    if(initial<.00001f)return {true,false,0,0};
    Joints candidate=joints;
    std::array<joint_rotation::Angles,3> original{};
    for(unsigned index=0;index<3;++index)
    {
        const auto input=chain.inputs[chain.count-3+index];
        const auto control=effective_control(input,profile);
        if(!control||!control->supported||!joint_rotation::decode(*control,rotation(joints[input]),original[index]))return {};
    }
    float error=initial;
    for(unsigned iteration=0;iteration<32&&error>.00005f;++iteration)
    {
        const float previous=error;
        for(int index=2;index>=0;--index)
        {
            const auto node=chain.count-3+index;
            const auto input=chain.inputs[node];
            const auto control=effective_control(input,profile);
            const auto from=subtract(fingertip(chain,frames),frames[node].position);
            const auto to=subtract(target,frames[node].position);
            if(length(from)<1e-7f||length(to)<1e-7f)continue;
            const auto desired_world=free_camera::multiply(shortest_arc(from,to),frames[node].orientation);
            const auto local=free_camera::multiply(inverse(frames[node-1].orientation),desired_world);
            joint_rotation::Angles angles{};
            if(!joint_rotation::decode(*control,local,angles,&original[index]))continue;
            if(use_limits)for(unsigned axis=0;axis<3;++axis)
            {
                const auto &limit=control->axes[axis];
                if(limit.clamped)angles[axis]=std::clamp(angles[axis],
                    std::min(original[index][axis],double(limit.minimum)),std::max(original[index][axis],double(limit.maximum)));
            }
            const auto old=candidate[input];
            rotation(candidate[input],joint_rotation::to_native(*control,angles));
            std::array<Frame,16> trial{};
            if(!evaluate_chain(candidate,chain,trial)){candidate[input]=old;continue;}
            const float next=length(subtract(fingertip(chain,trial),target));
            if(std::isfinite(next)&&next<error){error=next;frames=trial;}
            else candidate[input]=old;
        }
        if(previous-error<1e-7f)break;
    }
    if(use_limits)
    {
        const auto limit=validate_rotation_change(joints,candidate,profile);
        if(!limit)return {false,false,0,0,limit.status,limit.input,limit.axis};
    }
    const auto residual=length(subtract(world_point(root,fingertip(chain,frames)),world_target));
    if(!std::isfinite(residual))return {};
    joints=candidate;
    return {true,error>.0001f,residual,0};
}

inline Vec3 joint_handle_point(const rig::JointHandle &chain,const std::array<Frame,16> &frames)
{
    const auto &end=frames[chain.count-1];
    return end.position+free_camera::rotate(end.orientation,Vec3{chain.offset[0],chain.offset[1],chain.offset[2]}*end.terminal_scale);
}
inline EditResult solve_joint_point(Joints &joints,std::size_t index,const Matrix &root,Vec3 world_target,bool use_limits,const LimitProfile *profile)
{
    if(index>=rig::joint_handles.size())return {};
    const auto &chain=rig::joint_handles[index];std::array<Frame,16> frames{};
    Vec3 target{};
    if(!evaluate_chain(joints,chain,frames)||!local_point(root,world_target,target)||!finite(target))return {};
    const auto end=chain.count-1;
    if(length(subtract(world_point(root,joint_handle_point(chain,frames)),world_target))<1e-6f)return {true};
    auto candidate=joints;
    if(chain.offset!=std::array<float,3>{})
    {
        // An offset/segment marker rotates its own bone, never its parent.
        // Native scales and translations are preserved, including at limits.
        const auto control=effective_control(chain.input,profile);
        const auto from=subtract(joint_handle_point(chain,frames),frames[end].position);
        const auto to=subtract(target,frames[end].position);
        joint_rotation::Angles before{},after{};
        if(!control||!control->supported||length(to)<1e-6f||
            !joint_rotation::decode(*control,rotation(joints[chain.input]),before))return {};
        const auto desired=free_camera::multiply(inverse(frames[end-1].orientation),
            free_camera::multiply(shortest_arc(from,to),frames[end].orientation));
        if(!joint_rotation::decode(*control,desired,after,&before))return {};
        if(use_limits)for(unsigned axis=0;axis<3;++axis)
        {
            const auto &limit=control->axes[axis];
            if(limit.clamped)after[axis]=std::clamp(after[axis],std::min(before[axis],double(limit.minimum)),std::max(before[axis],double(limit.maximum)));
        }
        rotation(candidate[chain.input],joint_rotation::to_native(*control,after));
        if(!evaluate_chain(candidate,chain,frames))return {};
        const float residual=length(subtract(world_point(root,joint_handle_point(chain,frames)),world_target));
        if(!std::isfinite(residual))return {};
        joints=candidate;return {true,residual>.0001f,residual,0};
    }
    // Rotate existing anatomical ancestors; never translate or stretch bones.
    // Each small CCD step is checked against the original gesture baseline.
    for(unsigned pass=0;pass<12;++pass)
    {
        bool changed=false;
        const int first=chain.finger?11:1;
        for(int joint=end-1;joint>=first;--joint)
        {
            const auto input=chain.inputs[joint];const auto control=effective_control(input,profile);
            if(!control||!control->supported)continue;
            if(!evaluate_chain(candidate,chain,frames))return {};
            const auto from=subtract(frames[end].position,frames[joint].position),to=subtract(target,frames[joint].position);
            if(length(from)<1e-6f||length(to)<1e-6f)continue;
            auto arc=shortest_arc(from,to);
            const float angle=2*std::acos(std::clamp(arc.w,-1.0f,1.0f));
            if(angle>float(8*joint_rotation::radians))
                arc=free_camera::from_axis_angle(free_camera::normalized(Vec3{arc.x,arc.y,arc.z}),float(8*joint_rotation::radians));
            const auto next=free_camera::multiply(inverse(frames[joint-1].orientation),free_camera::multiply(arc,frames[joint].orientation));
            const auto old=candidate[input];rotation(candidate[input],next);
            if(use_limits&&!validate_rotation_change(joints,candidate,profile)){candidate[input]=old;continue;}
            changed=true;
        }
        if(!evaluate_chain(candidate,chain,frames))return {};
        if(length(subtract(frames[end].position,target))<.0001f||!changed)break;
    }
    const float residual=length(subtract(world_point(root,frames[end].position),world_target));
    if(!std::isfinite(residual))return {};
    joints=candidate;return {true,residual>.0001f,residual,0};
}

inline EditResult solve(Joints &joints,Handle handle,const Matrix &root,Vec3 world_target,bool use_limits=true,const LimitProfile *profile=nullptr)
{
    const auto h=static_cast<std::size_t>(handle);
    if(h>=handle_count||!finite(world_target))return {};
    if(h>=tip_handle_end)return solve_joint_point(joints,h-tip_handle_end,root,world_target,use_limits,profile);
    if(h>=limb_handle_count)return solve_finger(joints,h-limb_handle_count,root,world_target,use_limits,profile);
    const auto &chain=rig::chains[h%4];std::array<Frame,10> old{},now{};
    if(!evaluate_chain(joints,chain,old))return {};
    const auto upper=chain.count-3,middle=chain.count-2,end=chain.count-1;
    const auto a=old[upper].position,b=old[middle].position,c=old[end].position;
    Vec3 requested{};if(!local_point(root,world_target,requested))return {};
    if(length(subtract(world_point(root,h>=4?b:c),world_target))<1e-6f)return {true,false,0,0};
    if(length(subtract(requested,h>=4?b:c))<1e-5f)return {true,false,0,0};
    const auto target=h>=4?c:requested;
    const auto ab=subtract(b,a),bc=subtract(c,b),vector=subtract(target,a);
    const double first=length(ab),second=length(bc),distance=length(vector);
    if(std::min({first,second,distance})<1e-6||!std::isfinite(distance)||distance>1000)return {};
    const auto direction=vector*(1.0f/static_cast<float>(distance));
    const double reach=std::clamp(distance,std::abs(first-second)+1e-6,first+second-1e-6);
    const double along=(first*first-second*second+reach*reach)/(2*reach);
    const double height=std::sqrt(std::max(0.0,first*first-along*along));
    auto bend=h>=4?subtract(requested,a):ab;
    bend=subtract(bend,direction*free_camera::dot(bend,direction));
    if(length(bend)<1e-6)
    {
        if(h>=4)return {};
        const std::array<Vec3,3> axes{{{1,0,0},{0,1,0},{0,0,1}}};
        const auto axis=*std::min_element(axes.begin(),axes.end(),[&](Vec3 x,Vec3 y){
            return std::abs(free_camera::dot(direction,x))<std::abs(free_camera::dot(direction,y));});
        bend=free_camera::cross(direction,axis);
    }
    const auto joint=a+direction*static_cast<float>(along)+free_camera::normalized(bend)*static_cast<float>(height);
    const auto reached=a+direction*static_cast<float>(reach);
    const auto upper_rotation=free_camera::multiply(shortest_arc(ab,subtract(joint,a)),old[upper].orientation);
    const auto middle_rotation=free_camera::multiply(shortest_arc(bc,subtract(reached,joint)),old[middle].orientation);
    Joints candidate=joints;
    auto build=[&](Quat upper_world,Joints &output)
    {
        output=joints;
        rotation(output[chain.inputs[upper]],free_camera::multiply(inverse(old[upper-1].orientation),upper_world));
        if(!evaluate_chain(output,chain,now))return false;
        rotation(output[chain.inputs[middle]],free_camera::multiply(inverse(now[middle-1].orientation),middle_rotation));
        if(!evaluate_chain(output,chain,now))return false;
        rotation(output[chain.inputs[end]],free_camera::multiply(inverse(now[end-1].orientation),old[end].orientation));
        return evaluate_chain(output,chain,now);
    };
    if(!build(upper_rotation,candidate))return {};
    auto limits=use_limits?validate_rotation_change(joints,candidate,profile):LimitResult{};
    const auto middle_control=effective_control(chain.inputs[middle],profile);
    // G9 forearms have one locked Euler channel. The geometric solution has
    // a free upper-arm roll about its bone axis: choose that roll to retain the
    // native elbow/hand positions and wrist world orientation while satisfying
    // the locked channel. This is a bounded scalar root, not a post-hoc clamp.
    if(!limits&&middle_control&&middle_control->supported)
    {
        int locked=-1;
        for(unsigned axis=0;axis<3;++axis)
            if(middle_control->axes[axis].clamped&&middle_control->axes[axis].minimum==middle_control->axes[axis].maximum)
            {if(locked>=0){locked=-1;break;}locked=static_cast<int>(axis);}
        joint_rotation::Angles baseline{};
        if(locked>=0&&joint_rotation::decode(*middle_control,rotation(joints[chain.inputs[middle]]),baseline))
        {
            const auto roll_axis=free_camera::normalized(subtract(joint,a));
            auto rolled=[&](double angle)
            {
                return free_camera::multiply(free_camera::from_axis_angle(roll_axis,static_cast<float>(angle*joint_rotation::radians)),upper_rotation);
            };
            auto error=[&](double angle,double &value)
            {
                const auto local=free_camera::multiply(inverse(rolled(angle)),middle_rotation);
                joint_rotation::Angles channels{};
                if(!joint_rotation::decode(*middle_control,local,channels,&baseline))return false;
                value=channels[locked]-middle_control->axes[locked].minimum;return true;
            };
            double original_error=0,best=181;
            if(error(0,original_error))for(int sign:{-1,1})
            {
                double previous_angle=0,previous_error=original_error;
                for(int step=1;step<=18;++step)
                {
                    const double angle=sign*step*10.0;double next_error=0;
                    if(!error(angle,next_error))break;
                    if(previous_error*next_error<=0)
                    {
                        double low=previous_angle,high=angle,low_error=previous_error;
                        for(unsigned iteration=0;iteration<22;++iteration)
                        {
                            const double mid=(low+high)*.5;double mid_error=0;
                            if(!error(mid,mid_error))break;
                            if(low_error*mid_error<=0)high=mid;else{low=mid;low_error=mid_error;}
                        }
                        const double root_angle=(low+high)*.5;double residual=0;
                        Joints trial{};
                        if(std::abs(root_angle)<best&&error(root_angle,residual)&&std::abs(residual)<=joint_rotation::tolerance&&
                            build(rolled(root_angle),trial)&&validate_rotation_change(joints,trial,profile))
                        {candidate=trial;best=std::abs(root_angle);limits={};}
                    }
                    previous_angle=angle;previous_error=next_error;
                }
            }
        }
    }
    if(!limits)return {false,false,0,0,limits.status,limits.input,limits.axis};
    if(!evaluate_chain(candidate,chain,now))return {};
    const auto residual=length(subtract(world_point(root,now[end].position),world_point(root,target)));
    if(!std::isfinite(residual))return {};
    joints=candidate;
    return {true,std::abs(reach-distance)>1e-5,residual,0};
}

inline std::uint16_t handle_input(Handle handle)
{
    const auto index=static_cast<unsigned>(handle);
    if(index>=handle_count)return body_pose::joint_count;
    if(index>=tip_handle_end)return rig::joint_handles[index-tip_handle_end].input;
    if(index>=limb_handle_count)
    {const auto &chain=rig::finger_chains[index-limb_handle_count];return chain.inputs[chain.count-1];}
    const auto &chain=rig::chains[index%4];return chain.inputs[chain.count-(index>=4?2:1)];
}
inline bool handle_point(const Joints &joints,Handle handle,Vec3 &point)
{
    const auto index=static_cast<unsigned>(handle);
    if(index>=handle_count)return false;
    if(index>=tip_handle_end)
    {
        const auto &chain=rig::joint_handles[index-tip_handle_end];std::array<Frame,16> frames{};
        if(!evaluate_chain(joints,chain,frames))return false;
        point=joint_handle_point(chain,frames);return finite(point);
    }
    if(index>=limb_handle_count)
    {
        const auto &chain=rig::finger_chains[index-limb_handle_count];std::array<Frame,16> frames{};
        if(!evaluate_chain(joints,chain,frames))return false;
        point=fingertip(chain,frames);return finite(point);
    }
    const auto &chain=rig::chains[index%4];std::array<Frame,10> frames{};
    if(!evaluate_chain(joints,chain,frames))return false;
    point=frames[chain.count-(index>=4?2:1)].position;return finite(point);
}

// No internal lock, engine call, disk access or queued native pointer. The
// body runtime owns synchronization with its existing complete-consumer gate.
// UI threads send copied commands; synchronize/edit/release run under its
// exclusive gate, and descriptor/snapshot reads under its shared gate.
class Workspace
{
public:
    Workspace() { descriptor_.joints=working_.data(); }
    Workspace(const Workspace &)=delete;
    Workspace &operator=(const Workspace &)=delete;

    bool synchronize(Session session,const body_pose::PoseDescriptor *source,const Matrix &root,std::string_view source_id,
                     const std::array<Quat,2> *native_supplemental=nullptr,bool initial_limits=true,
                     const std::array<float,2> *native_scales=nullptr,const HandPoseLocks *retained_hands=nullptr)
    {
        if(!session.valid()||!source||!valid_root(root)||!valid_name(source_id))
        { release();return false; }
        if(!active_||session!=session_||source!=source_||key_.id!=source_id)
        {
            SourceKey key;if(!valid_source(*source)||!make_source_key(source_id,*source,key)){release();return false;}
            release();session_=session;source_=source;key_=std::move(key);root_=root;
            std::memcpy(working_.data(),source->joints,sizeof(working_));descriptor_=*source;descriptor_.joints=working_.data();
            for(unsigned i=0;native_supplemental&&i<rig::supplemental_inputs.size();++i)
            {
                if(!valid_quaternion((*native_supplemental)[i])){release();return false;}
                std::memcpy(working_[rig::supplemental_inputs[i]].values+4,&(*native_supplemental)[i],sizeof(Quat));
            }
            for(unsigned i=0;native_scales&&i<rig::supplemental_inputs.size();++i)
            {
                if(!valid_scale((*native_scales)[i])){release();return false;}
                scale(working_[rig::supplemental_inputs[i]],(*native_scales)[i]);
            }
            if(retained_hands)hand_locks_=*retained_hands;
            hand_locks_.apply(working_);
            baseline_=working_;
            for(unsigned i=0;i<2;++i)scale_reference_[i]=working_[rig::supplemental_inputs[i]].values[0];
            use_joint_limits_=initial_limits;
            active_=true;advance_revision();return active_;
        }
        if(std::memcmp(root.values,root_.values,sizeof(root.values))!=0)
        {
            if(drag_)cancel_drag(drag_);
            root_=root;advance_revision();
        }
        return active_;
    }
    void release()
    {
        active_=false;session_={};source_=nullptr;drag_={};undo_size_=0;
        pins_={};hand_locks_={};
        last_limit_={};use_joint_limits_=true;limit_profile_={};parameter_edit_=ParameterEdit::none;angle_reference_input_=body_pose::joint_count;
        descriptor_.valid_bits=nullptr;descriptor_.controls=nullptr;advance_revision();
    }
    const body_pose::PoseDescriptor *effective_descriptor(Session session) const
    { return active_&&session==session_?&descriptor_:nullptr; }
    const SourceKey &source_key() const { return key_; }
    // A native capture is its own starting pose. Reset and Undo must never
    // expose the bind rig used only for fingerprinting and protected fields.
    bool adopt_native_starting_pose(CommandToken token)
    {
        if(!accepts(token)||drag_||key_.id!=native_body::source_id)return false;
        baseline_=working_;
        undo_size_=0;advance_revision();return true;
    }
    Snapshot snapshot() const
    {
        Snapshot value{active_,static_cast<bool>(drag_),modified(),session_,revision_,undo_size_,{}};
        value.edit_status=last_limit_.status;value.limited_input=last_limit_.input;value.limited_axis=last_limit_.axis;
        value.use_joint_limits=use_joint_limits_;
        if(!active_)return value;
        for(std::size_t limb=0;limb<4;++limb)
        {
            std::array<Frame,10> chain{};
            if(!evaluate_chain(working_,rig::chains[limb],chain)){value.available=false;return value;}
            for(std::size_t offset:{std::size_t{0},std::size_t{4}})
            {
                const auto index=limb+offset;
                const auto node=rig::chains[limb].count-(offset?2:1);
                value.handles[index]={static_cast<Handle>(index),handle_names[index],world_point(root_,chain[node].position),pins_[index].enabled};
                for(unsigned p=0;p<4;++p)value.handles[index].limb[p]=world_point(root_,chain[rig::chains[limb].count-3+std::min(p,2u)].position);
            }
        }
        for(std::size_t finger=0;finger<rig::finger_chains.size();++finger)
        {
            const auto &chain=rig::finger_chains[finger];std::array<Frame,16> frames{};
            if(!evaluate_chain(working_,chain,frames)){value.available=false;return value;}
            const auto index=limb_handle_count+finger;
            value.handles[index]={static_cast<Handle>(index),chain.label,world_point(root_,fingertip(chain,frames)),pins_[index].enabled};
            for(unsigned p=0;p<3;++p)value.handles[index].limb[p]=world_point(root_,frames[chain.count-3+p].position);
            value.handles[index].limb[3]=value.handles[index].world;
        }
        for(unsigned i=0;i<rig::joint_handles.size();++i)
        {
            const auto &chain=rig::joint_handles[i];std::array<Frame,16> frames{};
            if(!evaluate_chain(working_,chain,frames)){value.available=false;return value;}
            const auto index=tip_handle_end+i;
            const auto found=std::find(rig::control_inputs.begin(),rig::control_inputs.end(),chain.input);
            if(found==rig::control_inputs.end()){value.available=false;return value;}
            auto &view=value.handles[index];
            view={static_cast<Handle>(index),chain.label?chain.label:rig::rotation_labels[found-rig::control_inputs.begin()],
                  world_point(root_,joint_handle_point(chain,frames)),pins_[index].enabled};
            for(unsigned p=0;p<4;++p)view.limb[p]=world_point(root_,frames[std::max(0,int(chain.count)-4+int(p))].position);
            if(chain.offset!=std::array<float,3>{})view.limb[3]=view.world;
            // Protect the outgoing limb too: a shoulder/finger-base panel
            // must not cover the hand/tip that its rotation actually moves.
            if(chain.finger)
            {
                for(unsigned finger=0;finger<rig::finger_chains.size();++finger)
                {
                    const auto &outgoing=rig::finger_chains[finger];
                    if(std::find(outgoing.inputs.begin()+11,outgoing.inputs.begin()+outgoing.count,chain.input)==outgoing.inputs.begin()+outgoing.count)continue;
                    view.limb=value.handles[limb_handle_count+finger].limb;break;
                }
            }
            else
            {
                for(unsigned limb=0;limb<rig::chains.size();++limb)
                {
                    const auto &outgoing=rig::chains[limb];
                    const auto first=outgoing.inputs.begin()+outgoing.count-(limb<2?4:3);
                    if(std::find(first,outgoing.inputs.begin()+outgoing.count,chain.input)==outgoing.inputs.begin()+outgoing.count)continue;
                    view.limb=value.handles[limb].limb;break;
                }
            }
        }
        for(auto &handle:value.handles)
        {
            const auto limits=limit_profile_.get(handle_input(handle.id));
            handle.limited=use_joint_limits_&&limits&&limits->enabled;
        }
        return value;
    }
    StatusSnapshot status_snapshot() const
    {return {active_,static_cast<bool>(drag_),session_,revision_,undo_size_,last_limit_.status,hand_locks_.enabled};}
    HandPoseLocks hand_pose_locks()const{return hand_locks_;}
    bool set_hand_pose_lock(CommandToken token,unsigned hand,bool enabled)
    {
        if(!accepts(token)||drag_||hand>=2)return false;
        if(hand_locks_.enabled[hand]==enabled)return true;
        if(enabled)hand_locks_.capture(hand,working_);else hand_locks_.enabled[hand]=false;
        last_limit_={};advance_revision();return true;
    }
    DragToken begin_drag(Handle handle,CommandToken token)
    {
        if(!accepts(token)||drag_||static_cast<unsigned>(handle)>=handle_count||next_drag_==std::numeric_limits<std::uint64_t>::max())return {};
        if(pins_[static_cast<unsigned>(handle)].enabled){last_limit_={EditStatus::pin_conflict};return {};}
        drag_={session_,++next_drag_};drag_handle_=handle;drag_origin_=working_;parameter_edit_=ParameterEdit::none;return drag_;
    }
    EditResult update_drag(DragToken token,Vec3 target)
    {
        if(!accepts(token)||parameter_edit_!=ParameterEdit::none)return {};
        Joints candidate=drag_origin_;
        auto result=solve(candidate,drag_handle_,root_,target,use_joint_limits_,&limit_profile_);
        last_limit_={result.status,result.limited_input,result.limited_axis};
        if(!result.accepted)return result;
        if(!preserve_pins(candidate,drag_origin_))return {false,false,0,revision_,EditStatus::pin_conflict};
        Vec3 reached{};
        if(!handle_point(candidate,drag_handle_,reached))return {};
        result.target_residual_m=length(subtract(world_point(root_,reached),target));
        result.clamped=result.clamped||result.target_residual_m>.0005f;
        if(std::memcmp(candidate.data(),working_.data(),sizeof(candidate))!=0)
        { working_=candidate;advance_revision(); }
        result.revision=revision_;return result;
    }
    bool commit_drag(DragToken token)
    {
        if(!accepts(token))return false;
        if(std::memcmp(drag_origin_.data(),working_.data(),sizeof(working_))!=0)push_undo(drag_origin_);
        drag_={};parameter_edit_=ParameterEdit::none;return true;
    }
    bool cancel_drag(DragToken token)
    {
        if(!accepts(token))return false;
        if(std::memcmp(drag_origin_.data(),working_.data(),sizeof(working_))!=0){working_=drag_origin_;advance_revision();}
        drag_={};parameter_edit_=ParameterEdit::none;last_limit_={};return true;
    }
    bool undo(CommandToken token)
    {
        if(!accepts(token)||drag_||!undo_size_)return false;
        restore(undo_[--undo_size_]);hand_locks_.apply(working_);reanchor_pins();last_limit_={};advance_revision();return true;
    }
    bool reset(CommandToken token)
    {
        if(!accepts(token)||drag_)return false;
        last_limit_={};
        pins_={};
        if(modified()){push_undo(working_);working_=baseline_;hand_locks_.apply(working_);advance_revision();}
        return true;
    }
    RotationView rotation_view(std::uint16_t input) const
    {
        const auto *control=joint_rotation::control(input);
        RotationView view{active_,control&&control->supported,{}};
        if(!active_||!view.supported)return view;
        joint_rotation::Angles angles{};
        const auto *reference=angle_reference_input_==input?&angle_reference_:nullptr;
        if(!joint_rotation::decode(*control,rotation(working_[input]),angles,reference)){view.available=false;return view;}
        for(unsigned axis=0;axis<3;++axis)view.degrees[axis]=static_cast<float>(angles[axis]);
        return view;
    }
    ScaleView scale_view(std::uint16_t input) const
    {
        if(!active_||!scalable_input(input)||!uniform_scale(working_[input]))return {};
        const auto side=std::find(rig::supplemental_inputs.begin(),rig::supplemental_inputs.end(),input)-rig::supplemental_inputs.begin();
        const double baseline=scale_reference_[side];
        return {true,static_cast<float>((working_[input].values[0]/baseline-1)*100),
            static_cast<float>((.01/baseline-1)*100),static_cast<float>((100/baseline-1)*100)};
    }
    DragToken begin_scale_edit(CommandToken token,std::uint16_t input)
    {
        if(!accepts(token)||drag_||!scale_view(input).available||next_drag_==std::numeric_limits<std::uint64_t>::max())return {};
        drag_={session_,++next_drag_};drag_origin_=working_;parameter_edit_=ParameterEdit::scale;rotation_input_=input;
        return drag_;
    }
    bool update_scale_edit(DragToken token,float percent)
    {
        if(!accepts(token)||parameter_edit_!=ParameterEdit::scale)return false;
        // The UI is an additive percentage over this session's original size.
        // Store/native values remain absolute dimensionless scale factors.
        const auto side=std::find(rig::supplemental_inputs.begin(),rig::supplemental_inputs.end(),rotation_input_)-rig::supplemental_inputs.begin();
        const float value=static_cast<float>(scale_reference_[side]*(1+double(percent)/100));
        if(!valid_scale(value)){last_limit_={EditStatus::invalid_request,rotation_input_,3};return false;}
        auto candidate=drag_origin_;scale(candidate[rotation_input_],value);
        if(!preserve_pins(candidate,drag_origin_))return false;
        last_limit_={};
        if(std::memcmp(candidate.data(),working_.data(),sizeof(candidate))!=0){working_=candidate;advance_revision();}
        return true;
    }
    bool match_other_scale(CommandToken token,std::uint16_t input)
    {
        if(!accepts(token)||drag_||!scalable_input(input))return false;
        const auto side=static_cast<std::size_t>(std::find(rig::supplemental_inputs.begin(),rig::supplemental_inputs.end(),input)-rig::supplemental_inputs.begin());
        const auto other=rig::supplemental_inputs[1-side];
        const double factor=double(working_[input].values[0])/scale_reference_[side];
        const float value=static_cast<float>(scale_reference_[1-side]*factor);
        if(!valid_scale(value))return false;
        auto candidate=working_;scale(candidate[other],value);
        if(!preserve_pins(candidate,working_))return false;
        last_limit_={};
        if(std::memcmp(candidate.data(),working_.data(),sizeof(candidate))!=0)
        {push_undo(working_);working_=candidate;advance_revision();}
        return true;
    }
    // Axis is the exact source X/Y/Z channel, labelled by rig metadata. Convert
    // through the matched source/native bind bases; do not relabel native axes.
    // An existing out-of-range pose is retained, but an edit cannot worsen it.
    bool rotate_joint(CommandToken token,std::uint16_t input,unsigned axis,float degrees)
    {
        if(!accepts(token)||drag_||axis>2||!std::isfinite(degrees)||std::abs(degrees)>15 ||
            std::find(rig::control_inputs.begin(),rig::control_inputs.end(),input)==rig::control_inputs.end())
        {last_limit_={EditStatus::invalid_request,input,static_cast<std::uint8_t>(axis)};return false;}
        const auto control=limit_profile_.control(input);
        if(!control||!control->supported){last_limit_={EditStatus::unsupported_joint,input,3};return false;}
        if(degrees==0)return true;
        joint_rotation::Angles before{};
        if(!joint_rotation::decode(*control,rotation(working_[input]),before))
        {last_limit_={EditStatus::invalid_rotation,input,3};return false;}
        auto after=before;after[axis]+=degrees;
        last_limit_=use_joint_limits_?joint_rotation::permits(*control,before,after):LimitResult{};
        if(!last_limit_)return false;
        const auto changed=joint_rotation::to_native(*control,after);
        if(!valid_quaternion(changed)){last_limit_={EditStatus::invalid_rotation,input,3};return false;}
        auto candidate=working_;rotation(candidate[input],changed);
        if(!preserve_pins(candidate,working_))return false;
        push_undo(working_);working_=candidate;advance_revision();return true;
    }
    // One atomic finger-only edit and one Undo, even for both hands. In
    // particular, do not run preserve_pins(): its IK can move unselected limbs.
    bool apply_hand_pose(CommandToken token,hand_poses::Side side,std::size_t preset,bool reset=false)
    {
        if(!accepts(token)||drag_||static_cast<unsigned>(side)>2||(!reset&&preset>=hand_poses::presets.size()))
        {last_limit_={EditStatus::invalid_request};return false;}
        auto candidate=working_;
        for(unsigned hand=0;hand<2;++hand)if(hand_poses::selected(side,hand)&&!hand_locks_.enabled[hand])
        for(unsigned finger=0;finger<5;++finger)
        {
            const auto &group=rig::finger_groups[hand*5+finger];
            for(unsigned joint=0;joint<group.count;++joint)
            {
                const auto input=group.inputs[joint];
                if(reset){std::memcpy(candidate[input].values+4,baseline_[input].values+4,sizeof(Quat));continue;}
                const auto control=limit_profile_.control(input);
                if(!control||!control->supported){last_limit_={EditStatus::unsupported_joint,input};return false;}
                const auto &shape=hand_poses::presets[preset];
                joint_rotation::Angles angles{};
                const double mirror=hand==0?1.:-1.;
                if(finger==0)
                {
                    constexpr std::array<double,3> bend{38,55,75};
                    angles[1]=mirror*bend[joint]*shape.curl[0];
                    if(joint==0){angles[0]=shape.thumb_twist;angles[2]=mirror*shape.thumb_spread;}
                }
                else if(joint>0)
                {
                    const double closed_index=finger==1?std::clamp((double(shape.curl[finger])-.7)/.3,0.,1.):0.;
                    angles[2]=-mirror*(hand_poses::finger_bend_degrees[joint-1]*shape.curl[finger]+
                        closed_index*hand_poses::closed_index_extra_bend[joint-1]);
                    if(joint==1)angles[1]=mirror*(shape.spread[finger-1]+closed_index*hand_poses::closed_index_spread);
                }
                joint_rotation::Angles before{};
                if(!joint_rotation::decode(*control,rotation(working_[input]),before))
                {last_limit_={EditStatus::invalid_rotation,input};return false;}
                last_limit_=use_joint_limits_?joint_rotation::permits(*control,before,angles):LimitResult{};
                if(!last_limit_)return false;
                const auto value=joint_rotation::to_native(*control,angles);
                if(!valid_quaternion(value)){last_limit_={EditStatus::invalid_rotation,input};return false;}
                rotation(candidate[input],value);
            }
        }
        for(unsigned i=0;i<handle_count;++i)if(pins_[i].enabled)
        {
            Vec3 point{};
            if(!handle_point(candidate,static_cast<Handle>(i),point)||length(subtract(point,pins_[i].model))>.00025f)
                return pin_failure();
        }
        last_limit_={};
        if(std::memcmp(candidate.data(),working_.data(),sizeof(candidate))!=0)
        {push_undo(working_);working_=candidate;advance_revision();}
        return true;
    }
    bool set_pin(CommandToken token,Handle handle,bool enabled)
    {
        const auto index=static_cast<unsigned>(handle);
        if(!accepts(token)||drag_||index>=handle_count)return false;
        if(pins_[index].enabled==enabled)return true;
        Vec3 point{};if(!handle_point(working_,handle,point))return false;
        pins_[index]={enabled,point};last_limit_={};advance_revision();return true;
    }
    bool set_joint_limits(CommandToken token,bool enabled)
    {
        if(!accepts(token)||drag_)return false;
        if(enabled!=use_joint_limits_){use_joint_limits_=enabled;last_limit_={};advance_revision();}
        return true;
    }
    bool set_joint_limit_enabled(CommandToken token,std::uint16_t input,bool enabled)
    {
        if(!accepts(token)||drag_)return false;
        auto value=limit_profile_.get(input);const auto *control=joint_rotation::control(input);
        if(!value||!control||!control->supported)return false;
        // With the master off, directly locking one bone must not silently
        // activate every other bone's retained/default limits.
        if(enabled&&!use_joint_limits_)
        {
            for(const auto other:rig::control_inputs)
                if(auto limits=limit_profile_.get(other)){limits->enabled=false;limit_profile_.set(other,*limits);}
            use_joint_limits_=true;
        }
        value->enabled=enabled;
        if(!limit_profile_.set(input,*value))return false;
        last_limit_={};advance_revision();return true;
    }
    std::optional<JointLimits> joint_limits(std::uint16_t input) const
    {return active_?limit_profile_.get(input):std::nullopt;}
    bool set_joint_limits(CommandToken token,std::uint16_t input,const JointLimits &value)
    {
        if(!accepts(token)||drag_)return false;
        const auto old=limit_profile_.get(input);
        if(!old||!limit_profile_.set(input,value))return false;
        if(*old!=value){last_limit_={};advance_revision();}
        return true;
    }
    // Sliders and typed values share one transaction. Every preview is built
    // from mouse-down values, so one Undo reverses the entire gesture and an
    // out-of-range preview cannot gradually expand the permitted excursion.
    DragToken begin_rotation_edit(CommandToken token,std::uint16_t input,unsigned axis)
    {
        const auto *control=joint_rotation::control(input);
        if(!accepts(token)||drag_||axis>2||!control||!control->supported||
            next_drag_==std::numeric_limits<std::uint64_t>::max())return {};
        const auto *reference=angle_reference_input_==input?&angle_reference_:nullptr;
        if(!joint_rotation::decode(*control,rotation(working_[input]),rotation_origin_,reference))return {};
        drag_={session_,++next_drag_};drag_origin_=working_;parameter_edit_=ParameterEdit::rotation;
        rotation_input_=input;rotation_axis_=axis;return drag_;
    }
    bool update_rotation_edit(DragToken token,float degrees)
    {
        if(!accepts(token)||parameter_edit_!=ParameterEdit::rotation||!std::isfinite(degrees)||std::abs(degrees)>360000)
        {last_limit_={EditStatus::invalid_request,rotation_input_,rotation_axis_};return false;}
        const auto control=limit_profile_.control(rotation_input_);
        auto angles=rotation_origin_;angles[rotation_axis_]=degrees;
        last_limit_=use_joint_limits_?joint_rotation::permits(*control,rotation_origin_,angles):LimitResult{};
        if(!last_limit_)return false;
        if(angles==rotation_origin_)
        {
            if(std::memcmp(working_.data(),drag_origin_.data(),sizeof(working_))!=0)
            {working_=drag_origin_;advance_revision();}
        }
        else
        {
            const auto quaternion=joint_rotation::to_native(*control,angles);
            if(!valid_quaternion(quaternion)){last_limit_={EditStatus::invalid_rotation,rotation_input_,rotation_axis_};return false;}
            auto candidate=drag_origin_;rotation(candidate[rotation_input_],quaternion);
            if(!preserve_pins(candidate,drag_origin_))return false;
            if(std::memcmp(working_.data(),candidate.data(),sizeof(candidate))!=0)
            {working_=candidate;advance_revision();}
        }
        angle_reference_input_=rotation_input_;angle_reference_=angles;return true;
    }
    bool export_record(CommandToken token,std::string_view name,bool custom,Record &out) const
    {
        if(!accepts(token)||drag_||!valid_name(name))return false;
        Record record;
        try{record.source=key_;record.name=name;}catch(...){return false;}
        record.custom=custom;
        for(std::size_t i=0;i<rig::owned_inputs.size();++i)record.owned[i]=working_[rig::owned_inputs[i]];
        for(unsigned i=0;i<rig::supplemental_inputs.size();++i)
        {
            const auto input=rig::supplemental_inputs[i];
            if(key_.id==native_body::source_id||std::memcmp(working_[input].values+4,baseline_[input].values+4,sizeof(Quat))!=0)
                record.supplemental[i]=rotation(working_[input]);
            if(key_.id==native_body::source_id||working_[input].values[0]!=baseline_[input].values[0])record.supplemental_scale[i]=working_[input].values[0];
        }
        out=std::move(record);return true;
    }
    bool import_record(CommandToken token,const Record &record)
    {
        if(!accepts(token)||drag_||!valid_name(record.name)||record.source!=key_)return false;
        Joints candidate=baseline_;
        for(std::size_t i=0;i<rig::owned_inputs.size();++i)
        {
            const auto input=rig::owned_inputs[i];const auto &saved=record.owned[i];const auto &base=source_->joints[input];
            if(!valid_quaternion(rotation(saved)))return false;
            for(std::size_t field=0;field<12;++field)
                if((field<4||field>7)&&std::memcmp(&saved.values[field],&base.values[field],sizeof(float))!=0 &&
                   !(key_.id==native_body::source_id && field>=8 && field<=10 &&
                     std::isfinite(saved.values[field]) && std::abs(saved.values[field])<=100000))return false;
            candidate[input]=saved;
        }
        for(unsigned i=0;i<rig::supplemental_inputs.size();++i)if(record.supplemental[i])
        {
            if(!valid_quaternion(*record.supplemental[i]))return false;
            std::memcpy(candidate[rig::supplemental_inputs[i]].values+4,&*record.supplemental[i],sizeof(Quat));
        }
        for(unsigned i=0;i<rig::supplemental_inputs.size();++i)if(record.supplemental_scale[i])
        {
            if(!valid_scale(*record.supplemental_scale[i]))return false;
            scale(candidate[rig::supplemental_inputs[i]],*record.supplemental_scale[i]);
        }
        // Older saved edits are grandfathered after the same quaternion and
        // protected-field validation. Loading never clamps or rewrites them;
        // subsequent edits use that loaded pose as their excursion baseline.
        hand_locks_.apply(candidate);
        last_limit_={};
        pins_={}; // Loading is an explicit pose replacement, not a constrained edit.
        if(std::memcmp(candidate.data(),working_.data(),sizeof(candidate))!=0)
        {push_undo(working_);working_=candidate;advance_revision();}
        return true;
    }

private:
    HandPoseLocks hand_locks_{};
    struct Pin {bool enabled=false;Vec3 model{};};
    std::array<Pin,handle_count> pins_{};
    void reanchor_pins()
    {
        // Undo explicitly restores a previous pose. Keep the user's chosen
        // locks, anchored to that restored pose rather than deforming Undo.
        for(unsigned i=0;i<handle_count;++i)if(pins_[i].enabled)
            handle_point(working_,static_cast<Handle>(i),pins_[i].model);
    }
    bool preserve_pins(Joints &candidate,const Joints &baseline)
    {
        if(!hand_locks_.matches(candidate))return pin_failure();
        if(std::none_of(pins_.begin(),pins_.end(),[](const Pin &pin){return pin.enabled;}))return true;
        // Targets are in the editor's model frame: whole-character placement
        // carries the locks, while local limb/body edits hold their positions.
        // Bounded projection never publishes a partially solved set of pins.
        constexpr float tolerance=.00025f;
        for(unsigned pass=0;pass<16;++pass)
        {
            bool settled=true;
            for(unsigned i=0;i<handle_count;++i)
            {
                if(!pins_[i].enabled)continue;
                Vec3 point{};const auto handle=static_cast<Handle>(i);
                if(!handle_point(candidate,handle,point))return pin_failure();
                if(length(subtract(point,pins_[i].model))<=tolerance)continue;
                settled=false;
                if(i>=4&&i<limb_handle_count)
                {
                    // A knee/elbow pin is an absolute point, unlike its drag
                    // marker (which steers the bend around a fixed endpoint).
                    const auto &chain=rig::chains[i%4];std::array<Frame,10> frames{};
                    if(!evaluate_chain(candidate,chain,frames))return pin_failure();
                    const auto upper=chain.count-3;
                    const auto from=subtract(point,frames[upper].position);
                    const auto to=subtract(pins_[i].model,frames[upper].position);
                    if(length(from)<1e-6f||length(to)<1e-6f)return pin_failure();
                    const auto orientation=free_camera::multiply(shortest_arc(from,to),frames[upper].orientation);
                    rotation(candidate[chain.inputs[upper]],free_camera::multiply(inverse(frames[upper-1].orientation),orientation));
                }
                else if(!solve(candidate,handle,eye_gaze::identity(),pins_[i].model,use_joint_limits_,&limit_profile_).accepted)
                    return pin_failure();
            }
            if(settled)
            {
                if(!hand_locks_.matches(candidate))return pin_failure();
                if(use_joint_limits_&&!validate_rotation_change(baseline,candidate,&limit_profile_))return pin_failure();
                return true;
            }
        }
        return pin_failure();
    }
    bool pin_failure(){last_limit_={EditStatus::pin_conflict};return false;}
    struct Undo { std::array<Quat,rig::control_inputs.size()> rotations{};std::array<float,2> scales{1,1}; };
    bool accepts(CommandToken token) const { return active_&&token.session==session_&&token.revision==revision_; }
    bool accepts(DragToken token) const { return active_&&drag_&&token.id==drag_.id&&token.session==session_; }
    bool modified() const { return active_&&std::memcmp(working_.data(),baseline_.data(),sizeof(working_))!=0; }
    void advance_revision()
    {
        if(revision_==std::numeric_limits<std::uint64_t>::max()){active_=false;drag_={};return;}
        ++revision_;
        if(active_&&source_)
        {
            std::memcpy(masks_.data(),source_->valid_bits,masks_.size());bool extra=false;
            for(const auto input:rig::supplemental_inputs)
                if(key_.id==native_body::source_id||std::memcmp(working_[input].values+4,baseline_[input].values+4,sizeof(Quat))!=0||
                    working_[input].values[0]!=baseline_[input].values[0])
                {
                    std::uint64_t word=0;std::memcpy(&word,masks_.data()+(input/64)*8,sizeof(word));
                    word|=std::uint64_t{1}<<(63-input%64);std::memcpy(masks_.data()+(input/64)*8,&word,sizeof(word));extra=true;
                }
            descriptor_.valid_bits=extra?masks_.data():source_->valid_bits;
        }
    }
    static bool valid_root(const Matrix &root)
    { Vec3 local{};return local_point(root,world_point(root,{}),local); }
    static bool valid_source(const body_pose::PoseDescriptor &source)
    {
        if(!source.joints||!source.valid_bits||!source.controls||source.hierarchy_id!=body_pose::hierarchy_id||source.reserved)return false;
        if(std::memcmp(source.valid_bits,body_pose::allowed_body_mask.data(),body_pose::validity_bytes)!=0)return false;
        for(std::size_t i=0;i<body_pose::joint_count;++i)
            for(float value:source.joints[i].values)if(!std::isfinite(value)||std::abs(value)>100000)return false;
        for(std::size_t i=0;i<body_pose::control_count;++i)if(!std::isfinite(source.controls[i]))return false;
        Joints copy{};std::memcpy(copy.data(),source.joints,sizeof(copy));std::array<Frame,10> frames{};
        for(const auto &chain:rig::chains)if(!evaluate_chain(copy,chain,frames))return false;
        return true;
    }
    void push_undo(const Joints &joints)
    {
        if(undo_size_==undo_.size())
        {std::move(undo_.begin()+1,undo_.end(),undo_.begin());--undo_size_;}
        auto &value=undo_[undo_size_++];
        for(std::size_t i=0;i<value.rotations.size();++i)value.rotations[i]=rotation(joints[rig::control_inputs[i]]);
        for(std::size_t i=0;i<value.scales.size();++i)value.scales[i]=joints[rig::supplemental_inputs[i]].values[0];
    }
    void restore(const Undo &value)
    {
        // Undo restores original float bits, including quaternion sign; do not
        // normalize a snapshot and silently alter a previously exact pose.
        for(std::size_t i=0;i<value.rotations.size();++i)std::memcpy(working_[rig::control_inputs[i]].values+4,&value.rotations[i],sizeof(Quat));
        for(std::size_t i=0;i<value.scales.size();++i)scale(working_[rig::supplemental_inputs[i]],value.scales[i]);
    }
    alignas(16) Joints working_{},drag_origin_{},baseline_{};
    std::array<float,2> scale_reference_{1,1};
    alignas(16) std::array<std::uint8_t,body_pose::validity_bytes> masks_{};
    body_pose::PoseDescriptor descriptor_{};
    const body_pose::PoseDescriptor *source_=nullptr;
    SourceKey key_{};
    Matrix root_{};
    Session session_{};
    DragToken drag_{};
    Handle drag_handle_{};
    bool active_=false;
    bool use_joint_limits_=true;
    enum class ParameterEdit {none,rotation,scale};
    ParameterEdit parameter_edit_=ParameterEdit::none;
    LimitProfile limit_profile_{};
    std::uint16_t rotation_input_=0,angle_reference_input_=body_pose::joint_count;
    std::uint8_t rotation_axis_=0;
    joint_rotation::Angles rotation_origin_{},angle_reference_{};
    std::uint64_t revision_=0,next_drag_=0;
    // Allocate the fixed history once, outside pose edits/native callbacks.
    // Keeping 120 snapshots inline can exhaust the host's small thread stack.
    std::vector<Undo> undo_=std::vector<Undo>(undo_capacity);
    std::size_t undo_size_=0;
    LimitResult last_limit_{};
};
}
