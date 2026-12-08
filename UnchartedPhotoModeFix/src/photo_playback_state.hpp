#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace photo_playback
{
constexpr std::size_t clock_count = 9;

struct ClockSnapshot
{
    std::uintptr_t manager = 0;
    std::array<std::int16_t, clock_count> pauses{};
};

// A fresh release is required after entering Photo Mode, regaining focus, or
// closing an overlay. A held hotkey can never become a synthetic new press.
class FreshKeyPress
{
public:
    bool update(bool photo_active, bool controls_allowed, bool down)
    {
        if (!photo_active || !controls_allowed)
        {
            armed_ = false;
            return false;
        }
        if (!down)
        {
            armed_ = true;
            return false;
        }
        const bool pressed = armed_;
        armed_ = false;
        return pressed;
    }

private:
    bool armed_ = false;
};

struct TogglePlan
{
    ClockSnapshot before{};
    ClockSnapshot after{};
    bool native_owned_before = false;
    bool native_owned_after = false;
    bool playing_after = false;
};

// Pure state/policy only. The caller reads/writes memory on the native game
// update thread. A plan releases exactly the observed Photo Mode contribution;
// it never restores an old absolute count or clears another pause owner's work.
class Session
{
public:
    bool observe_entry(const ClockSnapshot &before, const ClockSnapshot &after,
                       bool native_photo_pause_owned)
    {
        reset();
        if (!native_photo_pause_owned || !before.manager || before.manager != after.manager)
            return false;
        std::array<bool, clock_count> changed{};
        for (std::size_t index = 0; index < clock_count; ++index)
        {
            if (before.pauses[index] < 0 || after.pauses[index] < 0)
                return false;
            const int delta = static_cast<int>(after.pauses[index]) - before.pauses[index];
            if (delta != 0 && delta != 1)
                return false;
            changed[index] = delta == 1;
        }
        // Exact native entry sets: {1,0,2}, or {1,0,5,2}. An ambiguous
        // snapshot is not sufficient authority to release any pause counter.
        if (!changed[0] || !changed[1] || !changed[2])
            return false;
        for (std::size_t index : {std::size_t{3}, std::size_t{4}, std::size_t{6}, std::size_t{7}, std::size_t{8}})
            if (changed[index])
                return false;
        manager_ = after.manager;
        owned_clocks_ = changed;
        established_ = true;
        return true;
    }

    bool plan_toggle(const ClockSnapshot &current, bool native_photo_pause_owned,
                     TogglePlan &plan) const
    {
        if (!established_ || current.manager != manager_ ||
            native_photo_pause_owned == playing_)
            return false;
        TogglePlan candidate{current, current, native_photo_pause_owned, !native_photo_pause_owned, !playing_};
        for (std::size_t index = 0; index < clock_count; ++index)
        {
            const auto count = current.pauses[index];
            if (count < 0)
                return false;
            if (!owned_clocks_[index])
                continue;
            if ((!playing_ && count == 0) ||
                (playing_ && count == std::numeric_limits<std::int16_t>::max()))
                return false;
            candidate.after.pauses[index] = static_cast<std::int16_t>(count + (playing_ ? 1 : -1));
        }
        plan = candidate;
        return true;
    }

    // Call only after the exact plan was applied successfully. All counters
    // must be validated before the first write; write native ownership2593
    // last. An external native exit then skips an already released pause.
    bool commit_toggle(const TogglePlan &plan)
    {
        TogglePlan expected{};
        if (!plan_toggle(plan.before, plan.native_owned_before, expected) ||
            plan.after.manager != expected.after.manager || plan.after.pauses != expected.after.pauses ||
            plan.native_owned_after != expected.native_owned_after || plan.playing_after != expected.playing_after)
            return false;
        playing_ = plan.playing_after;
        return true;
    }

    void reset()
    {
        manager_ = 0;
        owned_clocks_.fill(false);
        established_ = false;
        playing_ = false;
    }

    bool established() const { return established_; }
    bool playing() const { return playing_; }

private:
    std::uintptr_t manager_ = 0;
    std::array<bool, clock_count> owned_clocks_{};
    bool established_ = false;
    bool playing_ = false;
};
}
