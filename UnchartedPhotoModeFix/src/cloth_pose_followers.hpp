#pragma once

#include "cloth_pose_math.hpp"
#include "cloth_pose_mapping.generated.hpp"
#include <cstring>

namespace cloth_pose
{
// Stack-owned replacement for final child input scratch. Native simulated joints
// and padding remain exact. Never publish this pointer outside one hierarchy call.
struct FollowerPlan
{
    std::array<body_pose::JointParams,109> joints{};

    template<class Solved>
    bool prepare(const mapping::Rig &rig, const std::array<Solved,651> &parent,
                 const std::array<bool,651> &present, const body_pose::JointParams *native,
                 const body_pose::JointParams *native_headb=nullptr,
                 const body_pose::JointParams *face_baseline=nullptr)
    {
        if (!native || !rig.followers || rig.followers>rig.count || rig.count>joints.size() ||
            !rig.parent || rig.parent[0]!=0 || !present[0]) return false;
        std::memcpy(joints.data(),native,rig.count*sizeof(joints[0]));
        // A native seek can refresh some child anchors before this callback.
        // Its missing-LOD offsets must use the paired pre-seek child/headb
        // snapshot; current inputs still own all untouched simulated fields.
        const auto *old = face_baseline ? face_baseline : native;
        Affine root;
        if (!solved_affine(parent[0].values,root) || !affine_joint(root,joints[0])) return false;
        Affine old_head,new_head,head_delta;
        bool have_head=false;
        if(present[44])
        {
            int anchor=-1;
            for(unsigned i=1;i<rig.followers;++i) if(rig.parent[i]==44) anchor=static_cast<int>(i);
            if(anchor>=0) have_head=joint_affine(old[anchor],old_head);
            else if(native_headb)
            {
                for(unsigned i=1;i<rig.followers;++i) if(rig.parent[i]==43) anchor=static_cast<int>(i);
                Affine heada,headb;
                if(anchor>=0 && joint_affine(old[anchor],heada) && joint_affine(*native_headb,headb))
                { old_head=multiply(heada,headb); have_head=true; }
            }
            Affine solved_head,identity{{1,0,0,0,0,1,0,0,0,0,1,0}},inverse_old;
            have_head=have_head && solved_affine(parent[44].values,solved_head) &&
                relative_affine(root,solved_head,new_head) && relative_affine(old_head,identity,inverse_old);
            if(have_head) head_delta=multiply(new_head,inverse_old);
        }
        for (unsigned i=1;i<rig.followers;++i)
        {
            const auto source=rig.parent[i];
            Affine world,local;
            if (source>=parent.size()) return false;
            if(present[source])
            {
                if(!solved_affine(parent[source].values,world) || !relative_affine(root,world,local)) return false;
            }
            else
            {
                // Native LOD skips high face segments, while child rigs retain
                // frozen native face anchors. Only proven headb descendants
                // may preserve that offset under the new rigid head transform.
                if(!rig.face || !rig.face[i] || !have_head || !joint_affine(old[i],world)) return false;
                local=multiply(head_delta,world);
            }
            if(!affine_joint(local,joints[i])) return false;
        }
        return true;
    }
};
}
