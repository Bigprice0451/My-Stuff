#pragma once
#include <Windows.h>
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace photo_folder_dialog
{
// The native screenshot picker calls IModalWindow::Show(NULL). Supply the
// render window as its owner so Windows restores the modal picker with the
// game. No file-dialog result, screenshot path or input binding is changed.
struct alignas(8) HookState
{
    void *trampoline;
    void *volatile owner;
    volatile LONG64 calls;
};
static_assert(offsetof(HookState, owner) == 8);
static_assert(offsetof(HookState, calls) == 16);
static_assert(sizeof(HookState) == 24);
extern "C" {
extern HookState photo_folder_hook_state;
void photo_folder_owner_hook();
}

class Runtime
{
public:
    static constexpr std::uintptr_t signature_rva = 0x1956348;
    static constexpr std::array<std::uint8_t, 15> signature = {
        0x48,0x8B,0x4C,0x24,0x40, 0x33,0xD2,
        0x48,0x8B,0x01,0xFF,0x50,0x18, 0x85,0xC0
    };

    // The host verifies the complete supported executable hash first.
    bool install(std::uintptr_t base, std::size_t size)
    {
        if (attempted_)
            return installed_.load(std::memory_order_acquire);
        attempted_ = true;
        if (!base || size < signature_rva + signature.size())
            return fail("Photo folder dialog: unsupported image range.");
        const auto address = base + signature_rva;
        MEMORY_BASIC_INFORMATION region{};
        if (address < base || VirtualQuery(reinterpret_cast<void *>(address), &region, sizeof(region)) != sizeof(region) ||
            region.State != MEM_COMMIT || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
            !(region.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            return fail("Photo folder dialog: native call is not executable.");
        const auto offset = address - reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        if (offset > region.RegionSize || signature.size() > region.RegionSize - offset ||
            std::memcmp(reinterpret_cast<void *>(address), signature.data(), signature.size()) != 0)
            return fail("Photo folder dialog: native call signature changed.");
        if (photo_folder_hook_state.trampoline)
            return fail("Photo folder dialog: hook already has an owner.");
        const auto result = MH_Initialize();
        if (result != MH_OK && result != MH_ERROR_ALREADY_INITIALIZED)
            return fail("Photo folder dialog: hook library initialization failed.");
        auto *target = reinterpret_cast<void *>(address + 7);
        if (MH_CreateHook(target, reinterpret_cast<void *>(&photo_folder_owner_hook),
                          &photo_folder_hook_state.trampoline) != MH_OK)
            return fail("Photo folder dialog: could not prepare hook.");
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&photo_folder_owner_hook), &pinned))
        {
            MH_RemoveHook(target);
            photo_folder_hook_state.trampoline = nullptr;
            return fail("Photo folder dialog: could not pin hook module.");
        }
        if (MH_EnableHook(target) != MH_OK)
            return fail("Photo folder dialog: could not enable hook.");
        installed_.store(true, std::memory_order_release);
        return true;
    }

    void set_window(HWND window)
    {
        DWORD process = 0;
        // Accept only this process's top-level render window. Refresh on each
        // presentation and clear on runtime destruction, including recreation.
        if (!window || !IsWindow(window) || GetAncestor(window, GA_ROOT) != window ||
            !GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId())
            window = nullptr;
        InterlockedExchangePointer(&photo_folder_hook_state.owner, window);
    }
    void clear_window() { InterlockedExchangePointer(&photo_folder_hook_state.owner, nullptr); }
    bool installed() const { return installed_.load(std::memory_order_acquire); }
    LONG64 calls() const { return InterlockedCompareExchange64(&photo_folder_hook_state.calls, 0, 0); }
    const char *error() const { return error_; }

private:
    bool fail(const char *message) { error_ = message; return false; }
    bool attempted_ = false;
    std::atomic<bool> installed_{false};
    const char *error_ = nullptr;
};
}
