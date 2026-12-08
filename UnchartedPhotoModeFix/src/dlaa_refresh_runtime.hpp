#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>
#include "dlaa_runtime.hpp"
#include "dlaa_refresh_offsets.h"

namespace dlaa_refresh
{
using Ticket = LONG64;
inline constexpr Ticket maximum_ticket = (std::numeric_limits<Ticket>::max)();

struct alignas(8) HookState
{
    void *trampoline;
    volatile LONG enabled;
    LONG reserved;
    volatile Ticket requested, dispatched, completed, failed, hits;
};
static_assert(offsetof(HookState, trampoline) == DLAA_REFRESH_STATE_TRAMPOLINE);
static_assert(offsetof(HookState, enabled) == DLAA_REFRESH_STATE_ENABLED);
static_assert(offsetof(HookState, requested) == DLAA_REFRESH_STATE_REQUESTED);
static_assert(offsetof(HookState, dispatched) == DLAA_REFRESH_STATE_DISPATCHED);
static_assert(offsetof(HookState, completed) == DLAA_REFRESH_STATE_COMPLETED);
static_assert(offsetof(HookState, failed) == DLAA_REFRESH_STATE_FAILED);
static_assert(offsetof(HookState, hits) == DLAA_REFRESH_STATE_HITS);
static_assert(sizeof(HookState) == DLAA_REFRESH_STATE_SIZE);

extern "C" {
extern HookState dlaa_refresh_hook_state;
void dlaa_refresh_hook();
}

inline bool native_mode(Ticket ticket) { return ticket > 0 && (ticket & 1) != 0; }

inline Ticket next_ticket(Ticket current, bool native)
{
    // Positive signed tickets keep the assembly's invalid-zero/negative guard
    // simple. Return zero on exhaustion rather than wrapping to an old request.
    if (current < 2 || (current >> 1) >= (maximum_ticket >> 1)) return 0;
    return (((current >> 1) + 1) << 1) | (native ? 1 : 0);
}

inline Ticket load(volatile Ticket &field) { return InterlockedCompareExchange64(&field, 0, 0); }

inline void advance(volatile Ticket &field, Ticket ticket)
{
    auto previous = load(field);
    while (ticket > previous)
    {
        const auto observed = InterlockedCompareExchange64(&field, ticket, previous);
        if (observed == previous) return;
        previous = observed;
    }
}

struct Snapshot
{
    Ticket requested = 0, dispatched = 0, completed = 0, failed = 0, hits = 0;
    bool pending() const { return requested != completed; }
    bool last_request_failed() const { return pending() && requested != 0 && requested == failed; }
};

class Runtime
{
public:
    Runtime() = default;
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    // The host first validates the supported executable and installs the NGX
    // GetUI/CreateFeature hooks. This adapter owns only the renderer midpoint.
    // It stays gated off until activate() is called after all hooks are ready.
    bool install(std::uintptr_t base, std::size_t image_size, bool saved_native,
                 const dlaa_runtime::Layout &layout=dlaa_runtime::lost_legacy_layout)
    {
        if (attempted_) return installed_ && base == base_;
        attempted_ = true;
        if (dlaa_refresh_hook_state.trampoline || base < 0x10000 ||
            image_size > (std::numeric_limits<std::uintptr_t>::max)() - base ||
            layout.refresh_range_end + 7 > image_size)
            return fail("DLAA refresh owner or image range is invalid.");

        const auto reader = [](std::uintptr_t address, void *out, std::size_t length)
        {
            SIZE_T copied = 0;
            return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address),
                                     out, length, &copied) && copied == length;
        };
        if (!dlaa_runtime::matches(reader, base, layout.refresh_sequence, layout.refresh_sequence_bytes) ||
            !dlaa_runtime::matches(reader, base, layout.refresh_hook, layout.refresh_hook_bytes) ||
            !dlaa_runtime::matches(reader, base, layout.refresh_call, layout.refresh_call_bytes) ||
            !dlaa_runtime::matches(reader, base, layout.refresh_test,
                std::array<std::uint8_t, 4>{0x41,0xF6,0xC4,0x02}))
            return fail("DLAA renderer refresh signatures did not match.");

        auto *target = reinterpret_cast<void *>(base + layout.refresh_hook);
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(target, &region, sizeof(region)) || region.State != MEM_COMMIT ||
            (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
            !(region.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            return fail("DLAA renderer midpoint is not executable committed memory.");
        const auto initialized = MH_Initialize();
        if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED)
            return fail("DLAA refresh could not initialize the existing hook library.");
        if (MH_CreateHook(target, reinterpret_cast<void *>(&dlaa_refresh_hook),
                          &dlaa_refresh_hook_state.trampoline) != MH_OK)
            return fail("DLAA refresh hook preparation failed.");
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&dlaa_refresh_hook), &pinned))
        {
            MH_RemoveHook(target);
            dlaa_refresh_hook_state.trampoline = nullptr;
            return fail("DLAA refresh could not pin its module.");
        }
        const Ticket initial = saved_native ? 3 : 2;
        InterlockedExchange64(&dlaa_refresh_hook_state.requested, initial);
        InterlockedExchange64(&dlaa_refresh_hook_state.dispatched, initial);
        if (MH_EnableHook(target) != MH_OK)
        {
            MH_DisableHook(target);
            return fail("DLAA renderer hook activation failed; refresh remains gated off.");
        }
        base_ = base;
        installed_ = true;
        error_ = nullptr;
        return true;
    }

    void activate()
    {
        if (installed_) InterlockedExchange(&dlaa_refresh_hook_state.enabled, 1);
    }

    // Request can be called by the UI. It writes add-on-owned memory only.
    // force=true also refreshes an already-selected mode after a late attach.
    bool request(bool native, bool force = false)
    {
        if (!installed_) return false;
        auto current = load(dlaa_refresh_hook_state.requested);
        for (;;)
        {
            if (!force && native_mode(current) == native) return true;
            const auto next = next_ticket(current, native);
            if (!next) return false;
            const auto observed = InterlockedCompareExchange64(&dlaa_refresh_hook_state.requested, next, current);
            if (observed == current) return true;
            current = observed;
        }
    }

    Ticket dispatched_ticket() const { return load(dlaa_refresh_hook_state.dispatched); }
    bool active_native_request() const { return native_mode(dispatched_ticket()); }

    // Installation can race an in-progress native optimal query. Retry that
    // exact ticket once without replacing a newer user choice. The host limits
    // automatic recovery to the initial generation; failures never loop.
    bool retry_current(Ticket ticket)
    {
        if (!installed_ || ticket != dispatched_ticket()) return false;
        const auto next = next_ticket(ticket, native_mode(ticket));
        return next && InterlockedCompareExchange64(&dlaa_refresh_hook_state.requested, next, ticket) == ticket;
    }

    // Capture ticket before the native creation, then call this afterward.
    // A late creation cannot acknowledge a newer request, and an older report
    // cannot move the completion counter backward. Foreign features are ignored.
    void creation_finished(Ticket ticket, const dlaa_runtime::CreationReport &report,int render_percent=100)
    {
        if (ticket < 2 || !report.observed || ticket != dispatched_ticket()) return;
        if (report.result != dlaa_runtime::success || !report.handle_created)
        {
            advance(dlaa_refresh_hook_state.failed, ticket);
            return;
        }
        const bool valid = dlaa_runtime::valid_dimension(report.input_width) &&
            dlaa_runtime::valid_dimension(report.input_height) &&
            dlaa_runtime::valid_dimension(report.output_width) &&
            dlaa_runtime::valid_dimension(report.output_height);
        const bool upscaling = valid && report.input_width <= report.output_width &&
            report.input_height <= report.output_height &&
            (report.input_width < report.output_width || report.input_height < report.output_height);
        const bool selected_scale=valid &&
            report.input_width==render_scale::dimension(report.output_width,render_percent) &&
            report.input_height==render_scale::dimension(report.output_height,render_percent);
        if (native_mode(ticket) ? selected_scale : upscaling)
            advance(dlaa_refresh_hook_state.completed, ticket);
        else
            advance(dlaa_refresh_hook_state.failed, ticket);
    }

    Snapshot snapshot() const
    {
        return {load(dlaa_refresh_hook_state.requested), load(dlaa_refresh_hook_state.dispatched),
                load(dlaa_refresh_hook_state.completed), load(dlaa_refresh_hook_state.failed),
                load(dlaa_refresh_hook_state.hits)};
    }
    const char *error() const { return error_; }

private:
    bool attempted_ = false, installed_ = false;
    std::uintptr_t base_ = 0;
    const char *error_ = "DLAA renderer refresh has not been installed.";
    bool fail(const char *message) { error_ = message; return false; }
};
} // namespace dlaa_refresh
