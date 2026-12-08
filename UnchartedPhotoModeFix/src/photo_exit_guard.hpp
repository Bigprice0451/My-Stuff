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
#include <limits>
#include "native_photo_callback.hpp"

namespace photo_exit_guard
{
// Supported tll.exe only; the host verifies the executable identity first.
// C1A550 is the common normal/forced Photo exit. At entry PhotoActive is still
// set: the native function clears it at C1AE22, then releases its clock owner
// at C1AECA. A callback at entry therefore precedes both operations without
// predicting an exit from keyboard or confirmation-menu state.
class Runtime
{
public:
    using Callback = void (*)();
    using PrepareExit = bool (*)(bool normal_exit);
    using AfterExit = void (*)(bool normal_exit);
    using CommitExit = bool (*)(bool normal_exit);
    Runtime() = default;
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    // Install once. This object and callback must live in the pinned host
    // module for the process lifetime. The callback must not throw or itself
    // request native Photo exit. It executes synchronously on the native caller.
    bool install(std::uintptr_t base, std::size_t image_size, Callback before_exit,
                 PrepareExit prepare_exit=nullptr, AfterExit after_exit=nullptr,
                 CommitExit commit_exit=nullptr)
    {
        if (attempted_)
            return installed() && base == base_ && before_exit == callback_ &&
                prepare_exit == prepare_ && after_exit == after_ && commit_exit == commit_;
        attempted_ = true;
        if (instance_ || !before_exit || !base || base > std::numeric_limits<std::uintptr_t>::max() - image_size ||
            exit_rva > image_size || signature.size() > image_size - exit_rva ||
            !executable_range(base + exit_rva, signature.size()))
            return fail("Photo exit guard identity or executable range did not validate.");
        std::array<std::uint8_t, signature.size()> actual{};
        SIZE_T copied = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(base + exit_rva),
                               actual.data(), actual.size(), &copied) || copied != actual.size() || actual != signature)
            return fail("Photo exit guard signature did not validate; no hook changed.");
        if (prepare_exit || commit_exit)
        {
            std::array<std::uint8_t, normal_signature.size()> caller{};
            if (normal_call_rva > image_size || caller.size() > image_size-normal_call_rva ||
                !executable_range(base+normal_call_rva,caller.size()) ||
                !ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(base+normal_call_rva),
                    caller.data(),caller.size(),&copied) || copied!=caller.size() || caller!=normal_signature)
                return fail("Photo normal-exit retry boundary did not validate; no hook changed.");
        }
        const auto initialized = MH_Initialize();
        if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED)
            return fail("Photo exit guard could not initialize the existing hook library.");
        auto *target = reinterpret_cast<void *>(base + exit_rva);
        if (MH_CreateHook(target, reinterpret_cast<void *>(&exit_hook), reinterpret_cast<void **>(&original_)) != MH_OK)
            return fail("Photo exit guard hook preparation failed.");
        HMODULE module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&exit_hook), &module))
        {
            MH_RemoveHook(target); // Never enabled; no native call can use it.
            original_ = nullptr;
            return fail("Photo exit guard could not pin its host; no hook enabled.");
        }
        // Publish every dependency before enabling. Even an activation/cleanup
        // failure leaves retained trampolines and their owner alive and usable.
        base_ = base;
        callback_ = before_exit;
        prepare_ = prepare_exit;
        after_ = after_exit;
        commit_ = commit_exit;
        instance_ = this;
        if (MH_EnableHook(target) != MH_OK)
        {
            MH_DisableHook(target);
            return fail("Photo exit guard activation failed.");
        }
        error_ = nullptr;
        installed_.store(true, std::memory_order_release);
        return true;
    }

    bool installed() const { return installed_.load(std::memory_order_acquire); }
    const char *error() const { return error_; }

private:
    static constexpr std::uintptr_t exit_rva = 0xC1A550;
    static constexpr std::uintptr_t normal_call_rva=0xC1521E, normal_return_rva=0xC15225;
    inline static constexpr std::array<std::uint8_t,20> normal_signature{
        0x33,0xD2,0xE8,0x2B,0x53,0x00,0x00,0x40,0x38,0x35,0x60,0xD3,0x2A,0x03,
        0x0F,0x84,0x68,0x10,0x00,0x00};
    inline static constexpr std::array<std::uint8_t, 26> signature{
        0x48,0x8B,0xC4,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
        0x48,0x8D,0xA8,0xF8,0xFB,0xFF,0xFF,0x48,0x81,0xEC,0xE0,0x04,0x00,0x00};
    // Native uses only DL (saved to R13B at C1A595), overwrites incoming RCX,
    // and reads no incoming stack arguments. Raw integer words deliberately
    // preserve all four register arguments, including upper RDX bits; declaring
    // a C++ bool parameter could normalize them. No floating arguments exist.
    using NativeExit = void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t);

    static void exit_hook(std::uintptr_t rcx, std::uintptr_t rdx, std::uintptr_t r8, std::uintptr_t r9)
    {
        auto &runtime = *instance_;
        native_photo_callback::ExitFence exit_fence;
        // Only this exact native caller rechecks PhotoActive and can safely
        // continue Photo update after a refused exit. Forced reset/shutdown
        // callers must always reach native teardown, even if recovery failed.
        const bool normal=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==
            runtime.base_+normal_return_rva && (rdx&0xFF)==0;
        {
            // Readiness and release form one short transaction. Drop the scope
            // before native teardown, which may wait on other scheduler jobs.
            native_photo_callback::Scope scope(native_photo_callback::Kind::exit);
            if(normal&&!scope)return;
            if(runtime.prepare_ && !runtime.prepare_(normal) && normal) return;
            if(normal&&!scope)return;
            runtime.callback_();
            if(normal&&!scope)return;
            // No consumer waits belong to this final action. Once audio has
            // been restored successfully, never cancel the native exit because
            // of a later scope revocation: that would leave audio playing in
            // frozen Photo. Drop Action and Scope before original can wait on
            // jobs; ExitFence still blocks unrelated actions through teardown.
            native_photo_callback::Action commit;
            if(normal&&!commit)return;
            if(commit && runtime.commit_ && !runtime.commit_(normal) && normal)return;
        }
        runtime.original_(rcx, rdx, r8, r9);
        if(runtime.after_) runtime.after_(normal);
    }
    static bool executable_range(std::uintptr_t address, std::size_t size)
    {
        MEMORY_BASIC_INFORMATION region{};
        if (!address || VirtualQuery(reinterpret_cast<const void *>(address), &region, sizeof(region)) != sizeof(region) ||
            region.State != MEM_COMMIT || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const auto access = region.Protect & 0xFF;
        if (access != PAGE_EXECUTE_READ && access != PAGE_EXECUTE_READWRITE && access != PAGE_EXECUTE_WRITECOPY)
            return false;
        const auto begin = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        return address >= begin && address - begin <= region.RegionSize && size <= region.RegionSize - (address - begin);
    }
    bool fail(const char *reason) { error_ = reason; return false; }

    inline static Runtime *instance_ = nullptr;
    NativeExit original_ = nullptr;
    Callback callback_ = nullptr;
    PrepareExit prepare_ = nullptr;
    AfterExit after_ = nullptr;
    CommitExit commit_ = nullptr;
    std::uintptr_t base_ = 0;
    std::atomic<bool> installed_{false};
    bool attempted_ = false;
    const char *error_ = "Photo exit guard is not installed.";
};
}
