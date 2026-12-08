#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include "native_taa_offsets.h"

namespace native_taa
{
struct alignas(8) HookState
{
    void *flag_trampoline;
    void *jitter_trampoline;
    std::uintptr_t game_base;
    volatile LONG requested;
    volatile LONG enabled;
    volatile LONG64 flag_hits;
    volatile LONG64 jitter_hits;
};
static_assert(sizeof(void *) == 8);
static_assert(offsetof(HookState, flag_trampoline) == NATIVE_TAA_STATE_FLAG_TRAMPOLINE);
static_assert(offsetof(HookState, jitter_trampoline) == NATIVE_TAA_STATE_JITTER_TRAMPOLINE);
static_assert(offsetof(HookState, game_base) == NATIVE_TAA_STATE_GAME_BASE);
static_assert(offsetof(HookState, requested) == NATIVE_TAA_STATE_REQUESTED);
static_assert(offsetof(HookState, enabled) == NATIVE_TAA_STATE_ENABLED);
static_assert(offsetof(HookState, flag_hits) == NATIVE_TAA_STATE_FLAG_HITS);
static_assert(offsetof(HookState, jitter_hits) == NATIVE_TAA_STATE_JITTER_HITS);
static_assert(sizeof(HookState) == NATIVE_TAA_STATE_SIZE);

extern "C" {
extern HookState native_taa_hook_state;
void native_taa_flag_hook();
void native_taa_jitter_hook();
}

enum class Status { unavailable, outside_photo, native_on, native_off, reconstruction_bypass };

struct Snapshot
{
    Status status = Status::unavailable;
    bool requested = false;
    LONG dlss_quality = 0;
    LONG fsr2_quality = 0;
    LONG64 flag_override_count = 0;
    LONG64 jitter_override_count = 0;
};

// One process-lifetime instance. The caller must first validate the supported
// tll.exe identity/hash using the host add-on's existing image guards. This
// adapter additionally checks both complete instruction signatures and every
// memory range it will read. It never invokes a native engine function.
class Runtime
{
public:
    Runtime() = default;
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    bool install(std::uintptr_t game_base, std::size_t image_size)
    {
        if (attempted_)
            return installed_.load(std::memory_order_acquire) && game_base == native_taa_hook_state.game_base;
        attempted_ = true;
        if (native_taa_hook_state.game_base != 0)
            return fail("Native TAA already has a runtime owner.");

        constexpr std::array<std::uint8_t, 15> flag_signature = {
            0x41, 0x88, 0x86, 0xF3, 0x14, 0x01, 0x00,
            0x48, 0x8D, 0x94, 0x24, 0xF0, 0x00, 0x00, 0x00
        };
        constexpr std::array<std::uint8_t, 18> jitter_signature = {
            0x45, 0x84, 0xF6, 0x74, 0x29, 0xC5, 0xC8, 0x57, 0x05,
            0x52, 0xF8, 0x5F, 0x01, 0xC4, 0xE2, 0x79, 0x18, 0xC0
        };
        if (!range_valid(game_base, image_size, NATIVE_TAA_FLAG_HOOK_RVA, flag_signature.size(), true) ||
            !range_valid(game_base, image_size, NATIVE_TAA_JITTER_HOOK_RVA, jitter_signature.size(), true) ||
            !range_valid(game_base, image_size, NATIVE_TAA_PHOTO_ACTIVE_RVA, 1, false) ||
            !range_valid(game_base, image_size, NATIVE_TAA_DLSS_QUALITY_RVA, sizeof(LONG), false) ||
            !range_valid(game_base, image_size, NATIVE_TAA_FSR2_QUALITY_RVA, sizeof(LONG), false))
            return fail("Native TAA image ranges did not validate.");

        auto *flag_target = reinterpret_cast<void *>(game_base + NATIVE_TAA_FLAG_HOOK_RVA);
        auto *jitter_target = reinterpret_cast<void *>(game_base + NATIVE_TAA_JITTER_HOOK_RVA);
        if (std::memcmp(flag_target, flag_signature.data(), flag_signature.size()) != 0 ||
            std::memcmp(jitter_target, jitter_signature.data(), jitter_signature.size()) != 0)
            return fail("Native TAA signatures did not validate; no hooks changed.");

        const MH_STATUS initialize = MH_Initialize();
        if (initialize != MH_OK && initialize != MH_ERROR_ALREADY_INITIALIZED)
            return fail("Native TAA could not initialize the existing hook library.");
        if (MH_CreateHook(flag_target, reinterpret_cast<void *>(&native_taa_flag_hook),
                          &native_taa_hook_state.flag_trampoline) != MH_OK)
            return fail("Native TAA flag-hook preparation failed.");
        if (MH_CreateHook(jitter_target, reinterpret_cast<void *>(&native_taa_jitter_hook),
                          &native_taa_hook_state.jitter_trampoline) != MH_OK)
        {
            MH_RemoveHook(flag_target); // Not enabled; no game instruction changed.
            native_taa_hook_state.flag_trampoline = nullptr;
            return fail("Native TAA jitter-hook preparation failed.");
        }

        // A partially activated hook must never point into an unloaded module.
        // Like the existing camera hooks, these remain for the process lifetime.
        HMODULE pinned_module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&native_taa_flag_hook), &pinned_module))
        {
            MH_RemoveHook(jitter_target);
            MH_RemoveHook(flag_target);
            native_taa_hook_state.flag_trampoline = nullptr;
            native_taa_hook_state.jitter_trampoline = nullptr;
            return fail("Native TAA could not pin its module; no hooks enabled.");
        }
        native_taa_hook_state.game_base = game_base;
        InterlockedExchange(&native_taa_hook_state.requested, 0);
        InterlockedExchange(&native_taa_hook_state.enabled, 0);

        // Both pass-through shims are prepared before any enable. MinHook
        // relocates 7 bytes at A and TEST/Jcc's exact 5 bytes at B; no AVX
        // instruction is copied into either trampoline. Target-specific
        // activation avoids consuming another component's pending queue.
        // The feature gate stays closed until BOTH enables succeed.
        if (MH_EnableHook(flag_target) != MH_OK || MH_EnableHook(jitter_target) != MH_OK)
        {
            // Keep any retained shim/trampoline pinned and its gate off even
            // if Windows prevents cleanup. Pass-through behavior remains safe.
            MH_DisableHook(flag_target);
            MH_DisableHook(jitter_target);
            return fail("Native TAA activation failed; its override remains disabled.");
        }
        InterlockedExchange(&native_taa_hook_state.enabled, 1);
        installed_.store(true, std::memory_order_release);
        error_ = nullptr;
        return true;
    }

    // Call from the native Photo update, including after original native exit.
    // The shim's independent PhotoActive check also restores native behavior
    // immediately, even before this reset executes. No bytes are unpatched.
    void synchronize_photo_session()
    {
        if (installed_.load(std::memory_order_acquire) && !photo_active())
            reset_session();
    }

    void reset_session()
    {
        if (installed_.load(std::memory_order_acquire))
            InterlockedExchange(&native_taa_hook_state.requested, 0);
    }

    // The host owns F7 edge detection and focus/menu gating. Holding a key
    // through entry or focus return must not call this as a fresh press.
    Status toggle_in_photo_mode()
    {
        synchronize_photo_session();
        const Status before = status();
        if (before != Status::native_on && before != Status::native_off)
            return before;
        InterlockedXor(&native_taa_hook_state.requested, 1);
        return status();
    }

    Status status() const
    {
        if (!installed_.load(std::memory_order_acquire))
            return Status::unavailable;
        if (!photo_active())
            return Status::outside_photo;
        if (quality(NATIVE_TAA_DLSS_QUALITY_RVA) != 0 || quality(NATIVE_TAA_FSR2_QUALITY_RVA) != 0)
            return Status::reconstruction_bypass;
        return InterlockedCompareExchange(&native_taa_hook_state.requested, 0, 0) != 0
            ? Status::native_off : Status::native_on;
    }

    Snapshot snapshot() const
    {
        Snapshot value;
        value.status = status();
        if (!installed_.load(std::memory_order_acquire))
            return value;
        value.requested = InterlockedCompareExchange(&native_taa_hook_state.requested, 0, 0) != 0;
        value.dlss_quality = quality(NATIVE_TAA_DLSS_QUALITY_RVA);
        value.fsr2_quality = quality(NATIVE_TAA_FSR2_QUALITY_RVA);
        value.flag_override_count = InterlockedCompareExchange64(&native_taa_hook_state.flag_hits, 0, 0);
        value.jitter_override_count = InterlockedCompareExchange64(&native_taa_hook_state.jitter_hits, 0, 0);
        return value;
    }

    const char *error() const { return error_; }

private:
    bool attempted_ = false;
    // Installation runs on present; Photo update can already execute in parallel.
    // Publish base/trampolines before either thread uses this runtime state.
    std::atomic<bool> installed_ = false;
    const char *error_ = "Native TAA has not been installed.";

    bool fail(const char *message) { error_ = message; return false; }
    bool photo_active() const
    {
        return *reinterpret_cast<volatile const std::uint8_t *>(
            native_taa_hook_state.game_base + NATIVE_TAA_PHOTO_ACTIVE_RVA) == 1;
    }
    LONG quality(std::uintptr_t rva) const
    {
        return *reinterpret_cast<volatile const LONG *>(native_taa_hook_state.game_base + rva);
    }

    static bool range_valid(std::uintptr_t base, std::size_t size, std::uintptr_t rva,
                            std::size_t length, bool executable)
    {
        if (base == 0 || rva > size || length > size - rva ||
            size > std::numeric_limits<std::uintptr_t>::max() - base)
            return false;
        std::uintptr_t cursor = base + rva;
        const std::uintptr_t end = cursor + length;
        while (cursor < end)
        {
            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(reinterpret_cast<const void *>(cursor), &info, sizeof(info)) ||
                info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
                return false;
            const DWORD protection = info.Protect & 0xFF;
            const bool readable = protection == PAGE_READONLY || protection == PAGE_READWRITE ||
                protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_READ ||
                protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
            const bool code = protection == PAGE_EXECUTE_READ || protection == PAGE_EXECUTE_READWRITE ||
                              protection == PAGE_EXECUTE_WRITECOPY;
            if (!readable || (executable && !code))
                return false;
            const std::uintptr_t region = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
            if (info.RegionSize > std::numeric_limits<std::uintptr_t>::max() - region ||
                region + info.RegionSize <= cursor)
                return false;
            cursor = region + info.RegionSize;
        }
        return true;
    }
};
} // namespace native_taa
