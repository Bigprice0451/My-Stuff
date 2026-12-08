#pragma once

#include "body_pose_data.hpp"
#include <cstring>

namespace body_pose
{
constexpr std::size_t base_joint_count = 89;

inline bool owns_base_joint(const PoseDescriptor &pose, std::size_t input)
{
    std::uint64_t word = 0;
    std::memcpy(&word, pose.valid_bits + (input / 64) * 8, sizeof(word));
    return (word & (std::uint64_t{1} << (63 - input % 64))) != 0;
}

// One complete base-segment interpreter invocation owns this stack-local plan.
// The native full-copy routine217B310 copies records synchronously and never
// retains its source pointer. The plan therefore survives every native use.
struct BaseCachePlan
{
    std::uintptr_t cache = 0;
    const PoseDescriptor *pose = nullptr;
    bool phase2 = false;
    bool captured = false;
    std::array<JointParams, base_joint_count> native{};
    std::array<JointParams, base_joint_count> bind{};
    std::array<JointParams, base_joint_count> merged{};

    template<class Reader>
    bool prepare(std::uintptr_t cache_address, std::uintptr_t hierarchy, const PoseDescriptor &selected,
                 bool cached_phase, Reader &read)
    {
        cache = cache_address;
        pose = &selected;
        phase2 = cached_phase;
        if (phase2)
        {
            if (!read(cache, native)) return false;
            merged = native;
            for (std::size_t input = 0; input < base_joint_count; ++input)
                if (owns_base_joint(selected, input)) merged[input] = selected.joints[input];
            captured = true;
        }
        else
        {
            std::uint32_t offset = 0;
            if (!read(hierarchy + 0x20, offset) || offset < 64 || offset > 65536 || !read(hierarchy + offset, bind))
                return false;
        }
        return true;
    }

    // Called immediately before OUR EvaluatePose(slot1). Native slot0 is the
    // current graph's final input, not a possibly stale previous-frame cache.
    // Invalid native inputs use the same hierarchy bind fallback as EndGroup.
    template<class Reader>
    bool capture_phase1(std::uintptr_t stack, Reader &read)
    {
        if (phase2) return true;
        std::uintptr_t group = 0, pointers = 0, joints = 0, validity = 0;
        std::array<std::uint8_t, 10> metadata{};
        std::array<std::uint64_t, 2> valid{};
        if (!read(stack + 0x20, group) || !read(group, metadata) ||
            metadata != std::array<std::uint8_t, 10>{89,0,27,0,2,0,0,0,0,0} ||
            !read(stack + 8, pointers) || !read(pointers, joints) ||
            !read(stack + 0x10, validity) || !read(validity, valid) || !read(joints, native))
            return false;
        for (std::size_t input = 0; input < base_joint_count; ++input)
            if (owns_base_joint(*pose, input) && !(valid[input / 64] & (std::uint64_t{1} << (63 - input % 64))))
                native[input] = bind[input];
        captured = true;
        return true;
    }

    // Caller verifies this exact cache is still owned, writable and inside the
    // native consumer boundary. Only posed anatomical inputs are restored;
    // fresh native face, float, attachment and other joint writes are retained.
    void restore_owned_inputs() const
    {
        if (!captured) return;
        for (std::size_t input = 0; input < base_joint_count; ++input)
            if (owns_base_joint(*pose, input))
                std::memcpy(reinterpret_cast<void *>(cache + input * sizeof(JointParams)), &native[input], sizeof(JointParams));
    }
};
}
