#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace cinematic_state
{
// Lost Legacy 1.4.21058.0, Steam build 11603225 only. These reads mirror the
// native cinematic-playing? query; no engine getter or worker-thread call is used.
// See PlaybackResearch/cinematic-state.md for the disassembly and live evidence.
namespace detail
{
constexpr std::uintptr_t manager_rva = 0x6C66478;
constexpr std::uintptr_t process_vtable_rva = 0x2B957A8;
constexpr std::uintptr_t movie_rva = 0x371A340;
constexpr std::uintptr_t movie_vtable_rva = 0x2B63370;
constexpr std::uint32_t playing_hash = 0x24AC1F3B;
constexpr std::uint32_t idle_hash = 0xAB2104B9;

template <typename Reader, typename T>
bool field(Reader &reader, std::uintptr_t object, std::size_t offset, T &value)
{
    if (object < 0x10000 || offset > std::numeric_limits<std::uintptr_t>::max() - object)
        return false;
    return reader(object + offset, &value, sizeof(value));
}

template <typename Reader, std::size_t N>
bool matches(Reader &reader, std::uintptr_t base, std::uintptr_t rva,
             const std::array<std::uint8_t, N> &expected)
{
    std::array<std::uint8_t, N> actual{};
    return field(reader, base, rva, actual) && actual == expected;
}

template <typename Reader>
bool supported(Reader &reader, std::uintptr_t base)
{
    // Guard the singleton load, zero-ID handle path, state-machine access and
    // movie predicate. The containing add-on separately verifies the game build.
    return matches(reader, base, 0x1D00324, std::array<std::uint8_t, 7>{0x48,0x8B,0x05,0x4D,0x61,0xF6,0x04}) &&
        matches(reader, base, 0x1D03AE8, std::array<std::uint8_t, 8>{0xC5,0xF8,0x10,0x81,0x88,0x00,0x00,0x00}) &&
        matches(reader, base, 0x1E8D731, std::array<std::uint8_t, 7>{0x4D,0x8B,0x9F,0xC0,0x00,0x00,0x00}) &&
        matches(reader, base, 0x1C81960, std::array<std::uint8_t, 4>{0x83,0x79,0x08,0x04});
}

// Original1D01510 records whether the preceding handle was generation-valid,
// then resets the selection timestamp to -2^62 before clearing the slots.
// Without an owned scene token, this interval is unknown, not proof of no
// active cinematic (notably for the guarded character-placement client).
template <typename Reader>
std::optional<bool> publication_pending(Reader &reader,std::uintptr_t manager)
{
    std::uint8_t previous_alive=0;
    std::int64_t published_time=0;
    if(!field(reader,manager,0xA8,previous_alive)||previous_alive>1)return std::nullopt;
    if(!previous_alive)return false;
    if(!field(reader,manager,0xB0,published_time))return std::nullopt;
    return published_time==-0x4000000000000000LL;
}

// The published manager slot is rebuilt every native update (1D01510), so
// consumers that already own a scene must validate that handle's lifetime
// independently during the empty publication interval. This is the same
// generation/type/state predicate used by the current-scene query below.
template <typename Reader>
std::optional<bool> handle_active(Reader &reader, std::uintptr_t base,
                                 std::uintptr_t node, std::uint32_t generation)
{
    std::uintptr_t process = 0;
    std::uint32_t actual_generation = 0;
    bool active = false;
    if (node && generation)
    {
        if (!field(reader, node, 8, process))
            return std::nullopt;
        if (process)
        {
            if (!field(reader, process, 0xBC, actual_generation))
                return std::nullopt;
            if (actual_generation == generation)
            {
                std::uintptr_t vtable = 0, state = 0, current = 0, pending = 0, descriptor = 0;
                std::uint32_t current_hash = 0, pending_hash = 0;
                std::uint8_t transition = 0, extension = 0;
                if (!field(reader, process, 0, vtable) || vtable != base + process_vtable_rva ||
                    !field(reader, process, 0x308, transition) || transition > 1 ||
                    !field(reader, process, 0x338, extension) || extension > 1 ||
                    !field(reader, process, 0xC0, state))
                    return std::nullopt;
                if (state)
                {
                    if (!field(reader, state, 0, current) || !field(reader, state, 8, pending))
                        return std::nullopt;
                    if (current && (!field(reader, current, 0x10, descriptor) || !descriptor ||
                        !field(reader, descriptor, 0x18, current_hash)))
                        return std::nullopt;
                    if (pending && !field(reader, pending, 0x18, pending_hash))
                        return std::nullopt;
                }
                // 1E8D650 accepts Playing unless Idle is pending, and also
                // accepts pending Playing. 1D03A80 additionally admits the two
                // native transition flags instead of relying on a stale handle.
                active = (current_hash == playing_hash && pending_hash != idle_hash) ||
                    pending_hash == playing_hash || transition != 0 || extension != 0;

                std::uintptr_t confirmed_state = 0, confirmed_current = 0, confirmed_pending = 0;
                std::uint8_t confirmed_transition = 0, confirmed_extension = 0;
                if (!field(reader, process, 0xC0, confirmed_state) || confirmed_state != state ||
                    !field(reader, process, 0x308, confirmed_transition) || confirmed_transition != transition ||
                    !field(reader, process, 0x338, confirmed_extension) || confirmed_extension != extension ||
                    (state && (!field(reader, state, 0, confirmed_current) || confirmed_current != current ||
                               !field(reader, state, 8, confirmed_pending) || confirmed_pending != pending)))
                    return std::nullopt;
            }
        }
    }

    // Native handles may change during streaming. Never report a torn read as
    // a cutscene ending. A consistently expired generation is natively inactive.
    std::uintptr_t confirmed_process = 0;
    std::uint32_t confirmed_actual_generation = 0;
    if ((node && generation && (!field(reader, node, 8, confirmed_process) || confirmed_process != process)) ||
        (process && (!field(reader, process, 0xBC, confirmed_actual_generation) || confirmed_actual_generation != actual_generation)))
        return std::nullopt;
    return active;
}

template <typename Reader>
std::optional<bool> in_engine(Reader &reader, std::uintptr_t base)
{
    std::uintptr_t manager=0,node=0,confirmed_manager=0,confirmed_node=0;
    std::uint32_t generation=0,confirmed_generation=0;
    if (!field(reader,base,manager_rva,manager)||!manager||
        !field(reader,manager,0x88,node)||!field(reader,manager,0x90,generation))return std::nullopt;
    auto active=handle_active(reader,base,node,generation);
    if(!node&&!generation)
    {
        const auto rebuilding=publication_pending(reader,manager);
        if(!rebuilding||*rebuilding)active=std::nullopt;
    }
    if (!field(reader,base,manager_rva,confirmed_manager)||confirmed_manager!=manager||
        !field(reader,manager,0x88,confirmed_node)||confirmed_node!=node||
        !field(reader,manager,0x90,confirmed_generation)||confirmed_generation!=generation)return std::nullopt;
    return active;
}
} // namespace detail

// Reader contract: bool(address, destination, byte_count), with failure leaving
// the game untouched. Call from the native update thread. Unknown is deliberately
// distinct from false so loading, unsupported types and inaccessible memory do
// not masquerade as a clean end of a cutscene.
template <typename Reader>
std::optional<bool> read_active(std::uintptr_t base, Reader &&reader)
{
    if (!detail::supported(reader, base))
        return std::nullopt;
    std::uintptr_t movie_vtable = 0;
    std::uint32_t movie_state = 0;
    if (!detail::field(reader, base, detail::movie_rva, movie_vtable) ||
        movie_vtable != base + detail::movie_vtable_rva ||
        !detail::field(reader, base, detail::movie_rva + 8, movie_state))
        return std::nullopt;
    if (movie_state == 4)
        return true;
    const auto result = detail::in_engine(reader, base);
    std::uint32_t confirmed_movie_state = 0;
    if (!detail::field(reader, base, detail::movie_rva + 8, confirmed_movie_state) || confirmed_movie_state != movie_state)
        return std::nullopt;
    return result;
}

#ifdef _WIN32
inline std::optional<bool> read_active(std::uintptr_t base)
{
    // ReadProcessMemory handles an unmapped page without an access violation;
    // unlike native handle resolution, this never sets an object's touched flag.
    const auto reader = [](std::uintptr_t address, void *destination, std::size_t size)
    {
        SIZE_T copied = 0;
        return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address),
                                 destination, size, &copied) && copied == size;
    };
    return read_active(base, reader);
}
#endif
} // namespace cinematic_state
