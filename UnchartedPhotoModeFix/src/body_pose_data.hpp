#pragma once

#include <cstddef>
#include <cstdint>
#include <array>

// Immutable, process-lifetime data consumed by Lost Legacy's native pose
// evaluator. These are animation input indices, not the 651 named-node indices.
namespace body_pose
{
constexpr std::uint32_t hierarchy_id = 0x4B0F5DE3;
constexpr std::size_t joint_count = 430;
constexpr std::size_t validity_bytes = 128;
constexpr std::size_t control_count = 28; // 27 native floats, padded to 16 bytes.
// Native input masks derived from the 70 anatomical BODY_NAMES in
// PoseLibrary/native_pose_format.py. Blocks1/2/4..7 and every facial/procedural
// input stay invalid. Tests compare these bytes with the parsed original rig.
inline constexpr std::array<std::uint8_t, validity_bytes> allowed_body_mask{
    0x00,0x00,0x38,0xFF,0x7F,0x00,0xFF,0x3F,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0x00,0x00,0x00,0xFC,0xFF,0xFF,0xFF,0xFF,0,0,0,0,0,0,0,0
};

struct alignas(16) JointParams { float values[12]; };
struct PoseDescriptor
{
    const std::uint8_t *valid_bits;
    const JointParams *joints;
    const float *controls;
    std::uint32_t hierarchy_id;
    std::uint32_t reserved;
};
struct PoseView
{
    const char *label;
    const PoseDescriptor *descriptor;
};
static_assert(sizeof(JointParams) == 48);
static_assert(sizeof(PoseDescriptor) == 32);
static_assert(offsetof(PoseDescriptor, joints) == 8);
static_assert(offsetof(PoseDescriptor, controls) == 16);
static_assert(offsetof(PoseDescriptor, hierarchy_id) == 24);
}
