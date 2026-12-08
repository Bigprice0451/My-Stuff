#pragma once

#include "body_pose_data.hpp"
#include "expression_pose_layout.generated.hpp"
#include <cmath>
#include <cstring>
#include <span>

namespace expression_pose
{
// Engine-input sanity bounds, shared by compiled faces and saved-face replay.
// These are not anatomical limits or a mesh-collision test. Capturing original
// native values uses a separate archival predicate and never normalizes them.
enum class JointError : std::uint8_t
{ none, non_finite, component_magnitude, non_unit_rotation, scale_range, translation_range };
struct JointValidation
{
    JointError error=JointError::none;
    std::uint8_t component=255;
    explicit operator bool() const {return error==JointError::none;}
};
inline JointValidation validate_joint_input(const body_pose::JointParams &joint)
{
    const auto &v=joint.values;
    for(std::uint8_t component=0;component<12;++component)
    {
        if(!std::isfinite(v[component]))return {JointError::non_finite,component};
        if(std::abs(v[component])>100000.0f)return {JointError::component_magnitude,component};
    }
    const float norm=v[4]*v[4]+v[5]*v[5]+v[6]*v[6]+v[7]*v[7];
    if(std::abs(norm-1.0f)>0.002f)return {JointError::non_unit_rotation,4};
    for(std::uint8_t axis=0;axis<3;++axis)
    {
        if(v[axis]<0.01f||v[axis]>10.0f)return {JointError::scale_range,axis};
        if(std::abs(v[8+axis])>10.0f)return {JointError::translation_range,static_cast<std::uint8_t>(8+axis)};
    }
    return {};
}
inline bool facial_segment(std::uint32_t segment) { return segment == 0 || (segment >= 3 && segment <= 6); }

// Native masks are MSB-first bits inside little-endian 64-bit words. Their
// 16-byte blocks describe input groups, not flat 430-joint array offsets.
inline bool owns(const std::uint8_t *mask, std::uint32_t segment, std::size_t local_input)
{
    if (!mask || !facial_segment(segment)) return false;
    const auto &group = layout::segments[segment];
    if (local_input >= group.direct_count) return false;
    std::uint64_t word = 0;
    std::memcpy(&word, mask + group.valid_block * 16 + (local_input / 64) * 8, sizeof(word));
    return (word & (std::uint64_t{1} << (63 - local_input % 64))) != 0;
}

inline bool valid_library(const body_pose::PoseView *poses, std::size_t count)
{
    if (!poses || !count || count > 4096) return false;
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto &view = poses[index];
        const auto *pose = view.descriptor;
        if (!view.label || !*view.label || !pose || pose->hierarchy_id != layout::hierarchy_id || pose->reserved ||
            !pose->joints || !pose->valid_bits || !pose->controls ||
            (reinterpret_cast<std::uintptr_t>(pose->joints) & 15) ||
            (reinterpret_cast<std::uintptr_t>(pose->valid_bits) & 15) ||
            (reinterpret_cast<std::uintptr_t>(pose->controls) & 15)) return false;
        bool any = false;
        for (std::size_t byte = 0; byte < body_pose::validity_bytes; ++byte)
        {
            if (pose->valid_bits[byte] & static_cast<std::uint8_t>(~layout::allowed_face_mask[byte])) return false;
            any = any || pose->valid_bits[byte];
        }
        if (!any) return false;
        for (std::size_t joint = 0; joint < body_pose::joint_count; ++joint)
            for (float value : pose->joints[joint].values)
                if (!std::isfinite(value) || std::abs(value) > 100000.0f) return false;
        for (std::size_t control = 0; control < body_pose::control_count; ++control)
            if (!std::isfinite(pose->controls[control])) return false;
        for (std::uint32_t segment = 0; segment <= 6; ++segment)
        {
            if (!facial_segment(segment)) continue;
            const auto &group = layout::segments[segment];
            for (std::size_t local = 0; local < group.direct_count; ++local)
            {
                if (!owns(pose->valid_bits, segment, local)) continue;
                if(!validate_joint_input(pose->joints[group.direct_start+local]))return false;
            }
        }
    }
    return true;
}

// The caller supplies the complete native named-node workspace, including the
// generated tail. Never resize it to direct_count: native programs write there.
inline bool apply_inputs(std::span<body_pose::JointParams> workspace, std::uint32_t segment,
                         const body_pose::PoseDescriptor &pose)
{
    if (!facial_segment(segment) || workspace.size() != layout::segments[segment].named_count) return false;
    const auto &group = layout::segments[segment];
    bool changed = false;
    for (std::size_t local = 0; local < group.direct_count; ++local)
        if (owns(pose.valid_bits, segment, local))
        {
            workspace[local] = pose.joints[group.direct_start + local];
            changed = true;
        }
    return changed;
}
}
