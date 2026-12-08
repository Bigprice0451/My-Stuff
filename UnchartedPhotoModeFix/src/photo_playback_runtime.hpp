#pragma once

#include <Windows.h>
#include <atomic>
#include <cstring>
#include <limits>
#include <mutex>
#include "photo_playback_state.hpp"
#include "native_photo_callback.hpp"

namespace photo_playback
{
// This adapter is called only by the existing native Photo Mode update hook.
// It never runs from a render callback. The native job can migrate between
// workers; host-authorized callbacks own any synchronous engine operations.
class Runtime
{
public:
    struct BeforeUpdate
    {
        bool active = false;
        bool valid = false;
        ClockSnapshot clocks{};
    };

    BeforeUpdate before_update(std::uintptr_t base)
    {
        BeforeUpdate before;
        before.active = byte(base, active_rva) != 0;
        if (!before.active)
            before.valid = read_clocks(base, before.clocks);
        return before;
    }

    // Returns true only when a requested toggle has been applied in full.
    bool after_update(std::uintptr_t base, const BeforeUpdate &before,
                      bool controls_allowed, bool space_down,
                      void (*before_resume)() = nullptr,
                      bool pause_requested = false, bool allow_space_toggle = true,
                      bool (*before_resume_check)() = nullptr,
                      bool (*before_clock_commit)() = nullptr)
    {
        std::unique_lock state_lock(state_gate_);
        if(state_revision_==std::numeric_limits<std::uint64_t>::max())return false;
        ++state_revision_;
        const bool active = byte(base, active_rva) != 0;
        const bool pressed = key_.update(active, controls_allowed, space_down);
        if (byte(base, active_rva) > 1 || byte(base, ownership_rva) > 1)
        {
            status_.store(-1, std::memory_order_relaxed);
            return false;
        }
        if (!active)
        {
            // Native exit checks ownership2593. A playing session already
            // released its pause and cleared that flag, so there is no extra
            // decrement or restoration to perform after exit.
            session_.reset();
            status_.store(0, std::memory_order_relaxed);
            return false;
        }
        ClockSnapshot current;
        if (!read_clocks(base, current))
        {
            status_.store(-1, std::memory_order_relaxed);
            return false;
        }
        if (!before.active)
        {
            if (!before.valid || !session_.observe_entry(before.clocks, current, byte(base, ownership_rva) != 0))
            {
                status_.store(-1, std::memory_order_relaxed);
                return false;
            }
        }
        if (!session_.established())
        {
            status_.store(-1, std::memory_order_relaxed);
            return false;
        }
        status_.store(session_.playing() ? 2 : 1, std::memory_order_relaxed);
        // Rewind acquires the same observed Photo pause contribution through
        // an explicit pause-only request. It never invents a Space edge or
        // clears unrelated pause owners. A consumed Space still disarms the
        // fresh-key filter so holding it cannot resume when rewind finishes.
        const bool toggle = pause_requested ? session_.playing() : pressed && allow_space_toggle;
        if (!toggle)
            return false;
        TogglePlan plan;
        if (!session_.plan_toggle(current, byte(base, ownership_rva) != 0, plan))
            return false;
        // Validate every target and the entire snapshot before the first write.
        // The hook commits on the native Photo update job.
        ClockSnapshot confirmed;
        if (!read_clocks(base, confirmed) || confirmed.manager != plan.before.manager ||
            confirmed.pauses != plan.before.pauses ||
            (byte(base, ownership_rva) != 0) != plan.native_owned_before)
            return false;
        // Drain pending rewind work before releasing frozen overrides. This
        // preparation must leave audio paused: a later barrier may revoke the
        // planned toggle. Audio activation belongs to the final commit below.
        const auto planned_revision=state_revision_;
        state_lock.unlock(); // Never hold playback state across consumer barriers.
        if(plan.playing_after && before_resume_check && !before_resume_check())
            return false;
        // Frozen-only overrides must relinquish ownership before the first
        // clock write. The callback runs on this same native update thread.
        if (plan.playing_after && before_resume)
            before_resume();
        state_lock.lock();
        if(state_revision_!=planned_revision)return false;
        // Preparation may drain asynchronous facial/attachment consumers. A
        // forced native exit can begin during that wait. Commit only inside a
        // still-authorized leaf action, after rechecking its complete snapshot.
        native_photo_callback::Action commit;
        if(!commit||byte(base,active_rva)!=1||!read_clocks(base,confirmed)||
            confirmed.manager!=plan.before.manager||confirmed.pauses!=plan.before.pauses||
            byte(base,ownership_rva)!=(plan.native_owned_before?1:0))return false;
        // All cancellable barriers and checks have completed. This callback
        // must be synchronous and must not wait for consumers. It owns checked
        // rollback and retained cleanup of any partial audio activation. A
        // successful activation goes directly into
        // the clock writes while Action prevents native teardown from racing.
        if(plan.playing_after&&before_clock_commit&&!before_clock_commit())return false;
        for (std::size_t index = 0; index < clock_count; ++index)
        {
            if (plan.before.pauses[index] != plan.after.pauses[index])
                *reinterpret_cast<volatile std::int16_t *>(current.manager + 0xA0 + index * 0x70) = plan.after.pauses[index];
        }
        byte(base, ownership_rva) = plan.native_owned_after ? 1 : 0;
        session_.commit_toggle(plan); // The validated plan cannot fail here.
        status_.store(session_.playing() ? 2 : 1, std::memory_order_relaxed);
        return true;
    }

    int status() const { return status_.load(std::memory_order_relaxed); }
    // Called on this same native update thread after observing the independent
    // foreground listener's generation. The worker never mutates key policy.
    void invalidate_input()
    {
        std::lock_guard lock(state_gate_);
        if(state_revision_!=std::numeric_limits<std::uint64_t>::max())++state_revision_;
        key_.update(false, false, false);
    }

private:
    static constexpr std::uintptr_t active_rva = 0x3EC258C;
    static constexpr std::uintptr_t ownership_rva = 0x3EC2593;

    static volatile std::uint8_t &byte(std::uintptr_t base, std::uintptr_t rva)
    {
        return *reinterpret_cast<volatile std::uint8_t *>(base + rva);
    }

    static bool writable(std::uintptr_t address, std::size_t size)
    {
        MEMORY_BASIC_INFORMATION region{};
        if (!address || VirtualQuery(reinterpret_cast<void *>(address), &region, sizeof(region)) != sizeof(region) ||
            region.State != MEM_COMMIT || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return false;
        const DWORD access = region.Protect & 0xFF;
        if (access != PAGE_READWRITE && access != PAGE_WRITECOPY &&
            access != PAGE_EXECUTE_READWRITE && access != PAGE_EXECUTE_WRITECOPY)
            return false;
        const auto begin = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        return address >= begin && address - begin <= region.RegionSize && size <= region.RegionSize - (address - begin);
    }

    static bool read_clocks(std::uintptr_t base, ClockSnapshot &snapshot)
    {
        const auto manager = *reinterpret_cast<volatile std::uintptr_t *>(base + 0x37E0250);
        if (!writable(manager, 0xA0 + (clock_count - 1) * 0x70 + sizeof(std::int16_t)) ||
            *reinterpret_cast<const std::uintptr_t *>(manager) != base + 0x28FB968 ||
            *reinterpret_cast<volatile std::uintptr_t *>(base + 0x3FE1088) != manager)
            return false;
        snapshot.manager = manager;
        for (std::size_t index = 0; index < clock_count; ++index)
        {
            snapshot.pauses[index] = *reinterpret_cast<volatile std::int16_t *>(manager + 0xA0 + index * 0x70);
            if (snapshot.pauses[index] < 0)
                return false;
        }
        return true;
    }

private:
    Session session_;
    FreshKeyPress key_;
    std::atomic<int> status_{0}; // 0 inactive, 1 paused, 2 playback requested, -1 unavailable.
    std::mutex state_gate_;
    std::uint64_t state_revision_=0;
};
}
