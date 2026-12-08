#pragma once

#include "pose_editor.hpp"
#include "expression_pose_layout.generated.hpp"
#include <mutex>
#include <span>

namespace native_body
{
enum class CaptureState {idle,queued,collecting,complete,incomplete,invalidated,invalid_data};
struct CaptureSnapshot
{
    CaptureState state=CaptureState::idle;
    std::uint32_t epoch=0,segments=0;
    std::uint64_t request=0,frame=0;
    std::array<body_pose::JointParams,70> joints{};
    std::array<std::optional<pose_editor::Quat>,2> rotations{};
    std::array<std::optional<float>,2> scales{};
};
// A one-frame body capture, independent of imported poses and facial capture.
// The game adapter supplies segment 0/2 from original hierarchy evaluations
// within its complete-consumer barrier. No pointer escapes those callbacks.
class Capture
{
public:
    bool request(std::uint32_t epoch)
    {
        std::lock_guard lock(mutex_);
        if(!available_||epoch!=snapshot_.epoch||next_==UINT64_MAX)return false;
        snapshot_={CaptureState::queued,epoch,0,++next_,0,{}};return true;
    }
    void update(bool available,std::uint32_t epoch)
    {
        std::lock_guard lock(mutex_);
        if(!available||epoch!=snapshot_.epoch)
        {snapshot_.state=CaptureState::invalidated;snapshot_.epoch=epoch;}
        else if(snapshot_.state==CaptureState::queued)snapshot_.state=CaptureState::collecting;
        else if(snapshot_.state==CaptureState::collecting)
            snapshot_.state=snapshot_.segments==5?CaptureState::complete:CaptureState::incomplete;
        available_=available;
    }
    void invalidate()
    {std::lock_guard lock(mutex_);available_=false;snapshot_.state=CaptureState::invalidated;}
    CaptureSnapshot snapshot() const {std::lock_guard lock(mutex_);return snapshot_;}
    bool active() const {std::lock_guard lock(mutex_);return snapshot_.state==CaptureState::collecting;}
    void reject(){std::lock_guard lock(mutex_);if(snapshot_.state==CaptureState::collecting)snapshot_.state=CaptureState::invalid_data;}
    bool observe(std::uint32_t epoch,unsigned segment,std::uint64_t frame,
                 std::span<const body_pose::JointParams> joints)
    {
        std::lock_guard lock(mutex_);
        if(snapshot_.state!=CaptureState::collecting||epoch!=snapshot_.epoch)return false;
        auto fail=[&]{snapshot_.state=CaptureState::invalid_data;return false;};
        if((segment!=0&&segment!=2)||!frame)return fail();
        const auto &group=expression_pose::layout::segments[segment];
        if(joints.size()!=group.named_count||(snapshot_.segments&(1u<<segment))||
           (snapshot_.frame&&snapshot_.frame!=frame))return fail();
        auto candidate=snapshot_.joints;
        if(segment==0)for(unsigned side=0;side<2;++side)
        {
            const auto &joint=joints[pose_editor::rig::supplemental_inputs[side]];
            if(!pose_editor::valid_quaternion(pose_editor::rotation(joint))||!pose_editor::uniform_scale(joint))return fail();
            snapshot_.rotations[side]=pose_editor::rotation(joint);snapshot_.scales[side]=joint.values[0];
        }
        for(std::size_t i=0;i<pose_editor::rig::owned_inputs.size();++i)
        {
            const auto input=pose_editor::rig::owned_inputs[i];
            if(input<group.direct_start||input>=group.direct_start+group.direct_count)continue;
            const auto &joint=joints[input-group.direct_start];
            const auto &bind=bind_joints[input];
            if(!pose_editor::valid_quaternion(pose_editor::rotation(joint)))return fail();
            for(unsigned field=0;field<12;++field)
            {
                // SIMD W lanes are not transform components. Native evaluation
                // may leave 1 or scratch bits there, while stored poses require
                // canonical bind padding. Validate actual scale/rotation/XYZ,
                // then canonicalize padding without changing the visible pose.
                if(field==3||field==11)continue;
                if(!std::isfinite(joint.values[field])||std::abs(joint.values[field])>100000)return fail();
                if(field<3&&joint.values[field]!=bind.values[field])return fail();
            }
            candidate[i]=joint;
            candidate[i].values[3]=bind.values[3];
            candidate[i].values[11]=bind.values[11];
        }
        snapshot_.joints=candidate;snapshot_.frame=frame;snapshot_.segments|=1u<<segment;return true;
    }
private:
    mutable std::mutex mutex_;
    CaptureSnapshot snapshot_{};
    std::uint64_t next_=0;
    bool available_=false;
};
}
