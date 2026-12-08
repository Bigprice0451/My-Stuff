#pragma once

#include "body_pose_data.hpp"
#include <array>
#include <algorithm>
#include <cstring>

namespace body_pose
{
// Native AnimCmdList, whose capacity and length are measured in 32-bit words.
struct CommandList
{
    std::uint32_t *data;
    std::uint32_t capacity;
    std::uint32_t size;
    std::uint32_t highest_slot;
    std::uint32_t padding;
    std::uint32_t *pending_group_slots;
};
static_assert(sizeof(CommandList) == 32);
static_assert(offsetof(CommandList, pending_group_slots) == 24);

enum class EditResult { inserted, no_group, malformed, insufficient_capacity };
constexpr std::uint32_t command_marker = 0x42504F53;

// Pure bounded editor. Inspect the COMPLETE segment before making any write.
// Unknown opcode lengths, a truncated phase, or inadequate native spare space
// leave every byte and the list length unchanged. No allocation is performed.
// This executes after CreateAnimCmdsForObject, before its caller submits jobs.
inline EditResult append_pose(CommandList &list, const PoseDescriptor &pose, std::uint32_t epoch = 0)
{
    struct Group { std::uint32_t begin, end; };
    std::array<Group, 8> groups{};
    std::size_t count = 0;
    std::uint32_t cursor = 0, begin = 0;
    bool segment = false, phase = false, group = false, finished = false;
    if (!list.data || list.size < 4 || list.size > list.capacity || list.capacity > 4096 ||
        list.pending_group_slots || list.highest_slot || pose.hierarchy_id != hierarchy_id)
        return EditResult::malformed;
    while (cursor < list.size)
    {
        const auto word = list.data[cursor];
        const auto opcode = word & 0xFFFF;
        const auto length = word >> 16;
        if (finished || opcode > 36 || length < 2 || length > list.size - cursor)
            return EditResult::malformed;
        switch (opcode)
        {
        case 0:
            if (cursor || segment || length != 2) return EditResult::malformed;
            segment = true;
            break;
        case 1:
            if (!segment || phase || group || length != 2) return EditResult::malformed;
            phase = true;
            break;
        case 2:
            if (!phase || group || length != 4 || count == groups.size() ||
                list.data[cursor + 1] != count || !list.data[cursor + 2] ||
                list.data[cursor + 2] > 64)
                return EditResult::malformed;
            begin = cursor;
            group = true;
            break;
        case 3:
            if (!phase || !group || length != 2) return EditResult::malformed;
            groups[count++] = {begin, cursor};
            group = false;
            break;
        case 4:
            if (!phase || group || length != 2) return EditResult::malformed;
            phase = false;
            break;
        case 5:
            if (!segment || phase || group || length != 2 || cursor + length != list.size)
                return EditResult::malformed;
            finished = true;
            break;
        default:
            if (!segment) return EditResult::malformed;
            break;
        }
        cursor += length;
    }
    if (!finished || phase || group) return EditResult::malformed;
    if (!count) return EditResult::no_group;
    const auto extra = static_cast<std::uint32_t>(count * 16);
    if (extra > list.capacity - list.size) return EditResult::insufficient_capacity;

    // Exact native AnimPoseLayer encoding at 1A775C0. Evaluate into temporary
    // slot 1; mode-1 weight-1 blend combines its validity mask with native slot 0.
    // A cleared validity bit leaves that native joint/expression untouched.
    std::array<std::uint32_t, 16> commands{
        0x000A000A, 1, pose.hierarchy_id, epoch, 0, 0, 0, 0, 0, 0,
        0x00060007, 0, 1, 0, 1, 0x3F800000
    };
    std::memcpy(commands.data() + 4, &pose.joints, sizeof(pose.joints));
    std::memcpy(commands.data() + 6, &pose.controls, sizeof(pose.controls));
    std::memcpy(commands.data() + 8, &pose.valid_bits, sizeof(pose.valid_bits));
    auto current_size = list.size;
    for (std::size_t index = count; index-- > 0;)
    {
        const auto &entry = groups[index];
        std::memmove(list.data + entry.end + commands.size(), list.data + entry.end,
                     (current_size - entry.end) * sizeof(std::uint32_t));
        std::memcpy(list.data + entry.end, commands.data(), sizeof(commands));
        list.data[entry.begin + 2] = std::max(list.data[entry.begin + 2], std::uint32_t{2});
        current_size += static_cast<std::uint32_t>(commands.size());
    }
    list.size = current_size;
    // BeginSegment's second word and EvaluatePose+0xC are ignored by the native
    // consumers at1AB9A74 and1ABA48B. The marker gives foreign lists an O(1)
    // pass-through; the per-pose epoch rejects old queued lists after re-entry.
    if (epoch) list.data[1] = command_marker;
    return EditResult::inserted;
}
}
