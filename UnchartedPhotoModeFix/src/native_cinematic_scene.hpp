#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include "cinematic_state.hpp"

// Exact-build, read-only preflight for native cinematic scrubbing. This header
// never calls an engine method, sets a touched flag, or writes a game pointer.
// It describes ONE current CinematicProcess; linked slave processes require
// separate collection before a scene-wide seek can be submitted.
namespace native_cinematic_scene
{
inline constexpr std::size_t max_actors = 64;
inline constexpr std::size_t max_sequences = 16;

struct Handle
{
    std::uintptr_t indirect = 0;
    std::uint32_t generation = 0;
    bool operator==(const Handle &) const = default;
};
struct Actor
{
    Handle handle{};
    std::uintptr_t actor = 0, vtable = 0, animation = 0, data = 0;
    std::uintptr_t ss = 0, ss_getter = 0, chain = 0;
    std::uint32_t sequence_count = 0, sequence = 0;
    float seconds = 0, normalized = 0;
    bool operator==(const Actor &) const = default;
};
struct Snapshot
{
    std::uintptr_t manager = 0, process = 0, state = 0, current_state = 0;
    std::uintptr_t actor_array = 0, master_chain = 0;
    Handle manager_current_handle{}, process_handle{}, master{}, slave_parent{}, preferred_master{};
    std::uint32_t cinematic_id = 0, actor_count = 0;
    std::uint32_t preferred_master_enabled = 0, movie_id = 0;
    std::uint32_t sequence_count = 0, sequence = 0;
    float seconds = 0, duration = 0, rate = 0;
    std::uint8_t native_paused = 0, movie_started = 0, movie_checked = 0;
    std::array<Actor, max_actors> actors{};
    bool operator==(const Snapshot &) const = default;
};
enum class Failure
{
    none, unsupported, movie, inactive, transition, pending_seek, malformed,
    missing_actor, unsupported_ss_getter, wrong_cinematic, unstable
};
struct Result
{
    Failure failure = Failure::none;
    std::optional<Snapshot> snapshot{};
    explicit operator bool() const { return snapshot.has_value(); }
};

namespace detail
{
using cinematic_state::detail::field;
using cinematic_state::detail::matches;

template<class Reader>
bool handle(Reader &read, std::uintptr_t at, std::size_t offset, Handle &out)
{
    return field(read, at, offset, out.indirect) &&
        field(read, at, offset + 8, out.generation);
}
template<class Reader>
bool resolve(Reader &read, const Handle &h, std::uintptr_t &object)
{
    std::uint32_t generation = 0;
    return h.indirect && h.generation && field(read, h.indirect, 8, object) && object &&
        field(read, object, 0xBC, generation) && generation == h.generation;
}
template<class Reader>
bool supported(Reader &read, std::uintptr_t base, std::size_t image_size)
{
    return base && image_size >= 0x6C66480 &&
        base <= std::numeric_limits<std::uintptr_t>::max() - image_size &&
        cinematic_state::detail::supported(read, base) &&
        matches(read, base, 0x1E8DF36, std::array<std::uint8_t,8>{0xC5,0xF8,0x10,0x81,0xD0,0x01,0,0}) &&
        matches(read, base, 0x1E8E480, std::array<std::uint8_t,8>{0xC5,0xFA,0x10,0x83,0x64,0x02,0,0}) &&
        matches(read, base, 0x1E48873, std::array<std::uint8_t,8>{0xC5,0xF8,0x11,0x97,0x28,0x02,0,0});
}

// Mirror only a complete, side-effect-free native getter. No disassembler,
// executable call, guessed actor offset or generic pointer chase is involved.
// The containing add-on checks the entire executable build; these bytes are
// additionally checked in the loaded image and retained in the stable snapshot.
template<class Reader>
bool ss_container(Reader &read, std::uintptr_t base, std::size_t image_size, Actor &out)
{
    std::array<std::uint8_t,8> code{};
    if (!field(read, out.actor, 0, out.vtable) || out.vtable < base ||
        out.vtable - base > image_size - 0x360 ||
        !field(read, out.vtable, 0x358, out.ss_getter) || out.ss_getter < base ||
        out.ss_getter - base > image_size - code.size() ||
        !field(read, out.ss_getter, 0, code) || code[0] != 0x48 ||
        (code[1] != 0x8B && code[1] != 0x8D) || code[2] != 0x81 || code[7] != 0xC3)
        return false;
    std::uint32_t offset = 0;
    std::memcpy(&offset, code.data()+3, sizeof(offset));
    if (offset < 0x100 || offset > 0x10000 || offset % 8 ||
        out.actor > std::numeric_limits<std::uintptr_t>::max() - offset)
        return false;
    if (code[1] == 0x8D) out.ss = out.actor + offset;
    else if (!field(read, out.actor, offset, out.ss)) return false;
    return out.ss != 0;
}

template<class Reader>
bool chain(Reader &read, std::uintptr_t at, std::uint32_t cinema,
           std::uint32_t &count, std::uint32_t &sequence, float &seconds,
           float &normalized, float &duration, float tick_seconds)
{
    std::uint32_t actual_cinema = 0;
    std::array<std::int64_t, max_sequences + 1> ticks{};
    if (!at || !field(read, at, 0x180, count) || !count || count > max_sequences ||
        !field(read, at, 0x184, actual_cinema) || actual_cinema != cinema ||
        !field(read, at, 0x228, sequence) || sequence >= count ||
        !field(read, at, 0x230, normalized) || !std::isfinite(normalized) || normalized < 0 || normalized > 1 ||
        !field(read, at, 0x238, seconds) || !std::isfinite(seconds) || seconds < 0)
        return false;
    for (std::size_t i = 0; i <= count; ++i)
        if (!field(read, at, 0x1A0 + i*8, ticks[i]) || ticks[i] < 0 ||
            (i && ticks[i] <= ticks[i-1])) return false;
    if (ticks[0] != 0) return false;
    // Match the native signed-int64 -> float conversion before multiplication.
    duration = static_cast<float>(ticks[count]) * tick_seconds;
    return std::isfinite(duration) && duration > 0 && seconds < duration;
}

template<class Reader>
Result once(Reader &read, std::uintptr_t base, std::size_t image_size, Handle selected = {})
{
    Snapshot s{};
    std::uintptr_t vtable = 0, pending = 0, descriptor = 0;
    std::uint32_t hash = 0, movie_state = 0, pending_seek = 0;
    std::uint8_t transition = 0, extension = 0;
    float tick_seconds = 0;
    const auto fail = [](Failure f) { return Result{f, std::nullopt}; };
    if (!field(read, base, cinematic_state::detail::movie_rva, vtable) ||
        vtable != base + cinematic_state::detail::movie_vtable_rva ||
        !field(read, base, cinematic_state::detail::movie_rva+8, movie_state)) return fail(Failure::unsupported);
    if (movie_state == 4) return fail(Failure::movie);
    if (!field(read, base, cinematic_state::detail::manager_rva, s.manager) || !s.manager ||
        !handle(read, s.manager, 0x88, s.manager_current_handle))
        return fail(Failure::inactive);
    s.process_handle = selected.indirect ? selected : s.manager_current_handle;
    if (!resolve(read, s.process_handle, s.process)) return fail(Failure::inactive);
    if (!field(read, s.process, 0, vtable) || vtable != base + cinematic_state::detail::process_vtable_rva ||
        !field(read, s.process, 0xC0, s.state) || !s.state ||
        !field(read, s.state, 0, s.current_state) || !s.current_state ||
        !field(read, s.state, 8, pending) ||
        !field(read, s.current_state, 0x10, descriptor) || !descriptor ||
        !field(read, descriptor, 0x18, hash)) return fail(Failure::malformed);
    if (hash != cinematic_state::detail::playing_hash) return fail(Failure::inactive);
    if (!field(read, s.process, 0x308, transition) || !field(read, s.process, 0x338, extension)) return fail(Failure::malformed);
    if (pending || transition || extension) return fail(Failure::transition);
    if (!field(read,s.process,0x1F8,s.preferred_master_enabled) ||
        !handle(read,s.process,0x200,s.preferred_master) ||
        !field(read,s.process,0x2BC,s.movie_id) ||
        !field(read,s.process,0x300,s.movie_started) ||
        !field(read,s.process,0x301,s.movie_checked)) return fail(Failure::malformed);
    // Playing can create a transition movie even with a pending seek. Reject
    // that exact branch before any scene mutation; do not alter native flags.
    if (!s.movie_checked && s.movie_id && !s.movie_started) return fail(Failure::transition);
    if (!field(read, s.process, 0x264, pending_seek)) return fail(Failure::malformed);
    if (pending_seek != 0xFF7FFFFF) return fail(Failure::pending_seek);
    if (!field(read, s.process, 0x160, s.cinematic_id) || !s.cinematic_id ||
        !field(read, s.process, 0x17C, s.actor_count) || !s.actor_count || s.actor_count > max_actors ||
        !field(read, s.process, 0x1C0, s.actor_array) || !s.actor_array ||
        !handle(read, s.process, 0x1D0, s.master) || !s.master.indirect || !s.master.generation ||
        !handle(read, s.process, 0x1E0, s.slave_parent) ||
        !field(read, s.process, 0x268, s.rate) || !std::isfinite(s.rate) || s.rate < 0 ||
        !field(read, s.process, 0x287, s.native_paused) || s.native_paused > 1 ||
        !field(read, base, 0x2BE8AE8, tick_seconds) ||
        std::bit_cast<std::uint32_t>(tick_seconds) != 0x2B5A740E)
        return fail(Failure::malformed);
    bool found_master = false;
    for (std::size_t i = 0; i < s.actor_count; ++i)
    {
        auto &a = s.actors[i];
        if (!handle(read, s.actor_array, i*16, a.handle) || !resolve(read, a.handle, a.actor))
            return fail(Failure::missing_actor);
        for (std::size_t j = 0; j < i; ++j)
            if (a.actor == s.actors[j].actor) return fail(Failure::malformed);
        if (!field(read, a.actor, 0x1A0, a.animation) || !a.animation ||
            !field(read, a.animation, 0x20, a.data) || !a.data) return fail(Failure::missing_actor);
        std::uintptr_t control = 0; Handle reciprocal{};
        if (!field(read, a.data, 0x10, control) || control != a.animation ||
            !handle(read, a.data, 0x1A8, reciprocal) || reciprocal != a.handle)
            return fail(Failure::missing_actor);
        if (!ss_container(read, base, image_size, a)) return fail(Failure::unsupported_ss_getter);
        Handle ss_owner{}, ss_cinematic{};
        if (!handle(read, a.ss, 0x10, ss_owner) || ss_owner != a.handle ||
            !handle(read, a.ss, 0x208, ss_cinematic) || ss_cinematic != s.process_handle ||
            !field(read, a.ss, 0x218, a.chain)) return fail(Failure::wrong_cinematic);
        float duration = 0;
        if (!chain(read, a.chain, s.cinematic_id, a.sequence_count, a.sequence,
                   a.seconds, a.normalized, duration, tick_seconds)) return fail(Failure::wrong_cinematic);
        if (a.handle == s.master)
        {
            if (found_master) return fail(Failure::malformed);
            found_master = true; s.master_chain = a.chain;
            s.sequence_count = a.sequence_count; s.sequence = a.sequence;
            s.seconds = a.seconds; s.duration = duration;
        }
    }
    if (!found_master) return fail(Failure::missing_actor);
    std::uintptr_t preferred = 0;
    if (s.preferred_master_enabled && resolve(read,s.preferred_master,preferred) &&
        s.preferred_master != s.master) return fail(Failure::transition);
    return {Failure::none, s};
}
} // namespace detail

// All fields used for a decision are read twice. A matching pair is an ordinary
// torn-read guard, not a native lock or permission to retain pointers for later
// mutation. Revalidate on the owning native boundary immediately before a seek.
template<class Reader>
Result read_current(std::uintptr_t base, std::size_t image_size, Reader &&reader)
{
    if (!detail::supported(reader, base, image_size)) return {Failure::unsupported, std::nullopt};
    auto first = detail::once(reader, base, image_size);
    if (!first) return first;
    const auto second = detail::once(reader, base, image_size);
    if (!second || *first.snapshot != *second.snapshot) return {Failure::unstable, std::nullopt};
    return first;
}

// Explicit linked-process inspection uses the same checks as the current
// process. The caller obtains this handle from the guarded registry snapshot.
template<class Reader>
Result read_process(std::uintptr_t base, std::size_t image_size, Handle process, Reader &&reader)
{
    if (!process.indirect || !process.generation || !detail::supported(reader, base, image_size))
        return {Failure::unsupported, std::nullopt};
    auto first = detail::once(reader, base, image_size, process);
    if (!first) return first;
    const auto second = detail::once(reader, base, image_size, process);
    if (!second || *first.snapshot != *second.snapshot) return {Failure::unstable, std::nullopt};
    return first;
}
} // namespace native_cinematic_scene
