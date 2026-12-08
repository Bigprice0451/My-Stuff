#define WIN32_LEAN_AND_MEAN
#include "raw_mouse_input.hpp"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <reshade.hpp>

namespace raw_mouse
{
namespace
{
using ReadRawInput = UINT(WINAPI *)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
ReadRawInput original_read = nullptr;
bool installed = false; // Installation belongs to ReShade's runtime thread.
std::atomic<HWND> target_window = nullptr;
std::atomic<bool> received_motion = false;
SRWLOCK motion_lock = SRWLOCK_INIT;
std::atomic<std::uint64_t> input_epoch = 0;
// Public invalidation token for hotkeys owned by the game update thread. Unlike
// input_epoch, routine menu/collection resets must not advance this token.
std::atomic<std::uint64_t> focus_generation_counter = 0;
std::uint64_t button_revision = 0; // Protected by motion_lock.
bool collecting = false;
bool require_button = true;
bool right_button_down = false;
Delta pending;
std::atomic<int> focus_monitor_state = 0; // 0 unstarted, 1 starting, 2 listening, -1 unavailable.

// Caller holds motion_lock. This also invalidates raw reads/key polls that
// started before a focus/menu/window transition but have not committed yet.
void clear_motion_state()
{
    collecting = false;
    pending = {};
    right_button_down = false;
    ++button_revision;
    input_epoch.fetch_add(1, std::memory_order_relaxed);
}

void CALLBACK foreground_changed(HWINEVENTHOOK, DWORD event, HWND foreground,
                                 LONG, LONG, DWORD, DWORD)
{
    if (event != EVENT_SYSTEM_FOREGROUND)
        return;
    // Use the queued event's window, not a fresh foreground query: a brief
    // away/return must still discard motion even if notification arrives late.
    AcquireSRWLockExclusive(&motion_lock);
    const HWND window = target_window.load(std::memory_order_relaxed);
    if (window != nullptr && foreground != window)
    {
        clear_motion_state();
        focus_generation_counter.fetch_add(1, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&motion_lock);
}

DWORD WINAPI focus_monitor_main(void *)
{
    // OUTOFCONTEXT callbacks are delivered on the registering thread. Keeping
    // this pump independent of camera/render updates handles native background
    // pauses. It owns no windows, changes no focus, and makes no engine calls.
    MSG message{};
    PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    const HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, &foreground_changed, 0, 0, WINEVENT_OUTOFCONTEXT);
    if (hook == nullptr)
    {
        focus_monitor_state.store(-1, std::memory_order_release);
        reshade::log::message(reshade::log::level::error,
            "Uncharted Free Camera: foreground listener failed; mouse collection disabled.");
        return 0;
    }
    foreground_changed(hook, EVENT_SYSTEM_FOREGROUND, GetForegroundWindow(), 0, 0, 0, 0);
    focus_monitor_state.store(2, std::memory_order_release);
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    // Normally the OS ends this pinned listener at process exit. If its queue
    // is closed first, unhook on this same thread and fail closed.
    UnhookWinEvent(hook);
    focus_monitor_state.store(-1, std::memory_order_release);
    AcquireSRWLockExclusive(&motion_lock);
    clear_motion_state();
    ReleaseSRWLockExclusive(&motion_lock);
    return 0;
}

bool start_focus_monitor()
{
    int expected = 0;
    if (focus_monitor_state.compare_exchange_strong(expected, 1, std::memory_order_acq_rel))
    {
        // The import observer and listener both outlive ReShade runtime
        // recreation. Pin before starting a callback into this module.
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                reinterpret_cast<LPCWSTR>(&focus_monitor_main), &pinned))
        {
            focus_monitor_state.store(-1, std::memory_order_release);
            return false;
        }
        HANDLE thread = CreateThread(nullptr, 0, &focus_monitor_main, nullptr, 0, nullptr);
        if (thread == nullptr)
        {
            focus_monitor_state.store(-1, std::memory_order_release);
            return false;
        }
        // No shutdown join from DllMain or a render callback. The pinned
        // thread sleeps in GetMessage for the process lifetime.
        CloseHandle(thread);
    }
    return focus_monitor_state.load(std::memory_order_acquire) > 0;
}

LONG bounded_sum(LONG previous, LONG delta)
{
    return static_cast<LONG>(std::clamp<std::int64_t>(
        static_cast<std::int64_t>(previous) + delta, -32768, 32768));
}

UINT WINAPI observe_raw_input(HRAWINPUT handle, UINT command, LPVOID data, PUINT size, UINT header_size)
{
    const std::uint64_t packet_epoch = input_epoch.load(std::memory_order_relaxed);
    const UINT copied = original_read(handle, command, data, size, header_size);
    const DWORD error = GetLastError();
    const HWND window = target_window.load(std::memory_order_relaxed);
    if (window != nullptr && GetForegroundWindow() == window && command == RID_INPUT &&
        data != nullptr && header_size == sizeof(RAWINPUTHEADER) && copied != UINT(-1) &&
        copied >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE))
    {
        const auto &input = *static_cast<const RAWINPUT *>(data);
        if (input.header.dwType == RIM_TYPEMOUSE &&
            (input.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0)
        {
            const LONG x = input.data.mouse.lLastX, y = input.data.mouse.lLastY;
            const USHORT buttons = input.data.mouse.usButtonFlags;
            AcquireSRWLockExclusive(&motion_lock);
            if (target_window.load(std::memory_order_relaxed) == window &&
                input_epoch.load(std::memory_order_relaxed) == packet_epoch)
            {
                if (buttons & RI_MOUSE_RIGHT_BUTTON_DOWN)
                {
                    right_button_down = true;
                    ++button_revision;
                }
                if (x != 0 || y != 0)
                {
                    received_motion.store(true, std::memory_order_relaxed);
                    if (collecting && (!require_button || right_button_down))
                    {
                        pending.x = bounded_sum(pending.x, x);
                        pending.y = bounded_sum(pending.y, y);
                    }
                }
                if (buttons & RI_MOUSE_RIGHT_BUTTON_UP)
                {
                    right_button_down = false;
                    ++button_revision;
                }
            }
            ReleaseSRWLockExclusive(&motion_lock);
        }
    }
    // Preserve the exact result, packet contents and error state the game sees.
    SetLastError(error);
    return copied;
}

void **find_raw_input_import()
{
    auto *base = reinterpret_cast<std::uint8_t *>(GetModuleHandleW(nullptr));
    if (!base) return nullptr;
    const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 4096) return nullptr;
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return nullptr;
    const std::size_t bytes = nt->OptionalHeader.SizeOfImage;
    const auto valid = [bytes](std::uint64_t offset, std::size_t length) {
        return offset < bytes && length <= bytes - offset;
    };
    const auto &directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress || !valid(directory.VirtualAddress, directory.Size)) return nullptr;
    for (std::size_t offset = 0; offset + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= directory.Size;
         offset += sizeof(IMAGE_IMPORT_DESCRIPTOR))
    {
        const auto &entry = *reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR *>(base + directory.VirtualAddress + offset);
        if (!entry.Name) break;
        if (!valid(entry.Name, sizeof("USER32.dll")) ||
            _strnicmp(reinterpret_cast<const char *>(base + entry.Name), "USER32.dll", sizeof("USER32.dll")) != 0 ||
            !entry.OriginalFirstThunk || !entry.FirstThunk) continue;
        for (std::size_t index = 0; ; ++index)
        {
            const std::uint64_t name_offset = entry.OriginalFirstThunk + index * sizeof(IMAGE_THUNK_DATA64);
            const std::uint64_t slot_offset = entry.FirstThunk + index * sizeof(IMAGE_THUNK_DATA64);
            if (!valid(name_offset, sizeof(IMAGE_THUNK_DATA64)) || !valid(slot_offset, sizeof(void *))) break;
            const auto &thunk = *reinterpret_cast<const IMAGE_THUNK_DATA64 *>(base + name_offset);
            if (!thunk.u1.AddressOfData) break;
            if (IMAGE_SNAP_BY_ORDINAL64(thunk.u1.Ordinal)) continue;
            if (valid(thunk.u1.AddressOfData, sizeof(WORD) + sizeof("GetRawInputData")) &&
                std::memcmp(base + thunk.u1.AddressOfData + sizeof(WORD), "GetRawInputData", sizeof("GetRawInputData")) == 0 &&
                slot_offset % alignof(void *) == 0)
                return reinterpret_cast<void **>(base + slot_offset);
        }
    }
    return nullptr;
}
}

Delta consume(bool enabled, bool require_right_button)
{
    const HWND window = target_window.load(std::memory_order_relaxed);
    const std::uint64_t query_epoch = input_epoch.load(std::memory_order_relaxed);
    enabled = enabled && window != nullptr &&
        focus_monitor_state.load(std::memory_order_acquire) == 2 && GetForegroundWindow() == window;
    AcquireSRWLockExclusive(&motion_lock);
    if (!enabled || target_window.load(std::memory_order_relaxed) != window)
    {
        clear_motion_state();
        ReleaseSRWLockExclusive(&motion_lock);
        return {};
    }
    if (input_epoch.load(std::memory_order_relaxed) != query_epoch)
    {
        ReleaseSRWLockExclusive(&motion_lock);
        return {};
    }
    if (collecting)
    {
        const Delta result = pending;
        pending = {};
        require_button = require_right_button;
        ReleaseSRWLockExclusive(&motion_lock);
        return result;
    }
    // Poll only when acquiring input ownership. Thereafter raw packet order
    // owns the button gate: GetAsyncKeyState can already report button-up while
    // the game's message queue still contains the last held-button movements.
    // Keep external calls outside motion_lock. A newer packet/reset wins over
    // this poll, so releasing the lock cannot reverse raw button ordering.
    const std::uint64_t epoch = input_epoch.load(std::memory_order_relaxed);
    const std::uint64_t revision = button_revision;
    ReleaseSRWLockExclusive(&motion_lock);
    const bool sampled_button = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    AcquireSRWLockExclusive(&motion_lock);
    if (input_epoch.load(std::memory_order_relaxed) != epoch ||
        target_window.load(std::memory_order_relaxed) != window)
    {
        ReleaseSRWLockExclusive(&motion_lock);
        return {};
    }
    if (button_revision == revision)
        right_button_down = sampled_button;
    require_button = require_right_button;
    collecting = true;
    ReleaseSRWLockExclusive(&motion_lock);
    return {};
}

void detach()
{
    AcquireSRWLockExclusive(&motion_lock);
    target_window.store(nullptr, std::memory_order_relaxed);
    clear_motion_state();
    focus_generation_counter.fetch_add(1, std::memory_order_release);
    ReleaseSRWLockExclusive(&motion_lock);
    // The camera module is pinned. Keep its passive import observer installed:
    // undoing an import chain during runtime recreation could break other mods.
}

bool attach(HWND window)
{
    DWORD process = 0;
    if (!window || !GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId()) return false;
    if (!installed)
    {
        void **slot = find_raw_input_import();
        if (!slot || !*slot) return false;
        void *previous = *slot;
        DWORD protection = 0;
        if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &protection)) return false;
        original_read = reinterpret_cast<ReadRawInput>(previous);
        installed = InterlockedCompareExchangePointer(slot, reinterpret_cast<void *>(&observe_raw_input), previous) == previous;
        DWORD unused = 0;
        if (!VirtualProtect(slot, sizeof(void *), protection, &unused))
            reshade::log::message(reshade::log::level::error, "Uncharted Free Camera: could not restore mouse import page protection.");
        if (!installed) return false;
        reshade::log::message(reshade::log::level::info, "Uncharted Free Camera: observing the game's GetRawInputData import.");
    }
    if (target_window.load(std::memory_order_relaxed) != window)
    {
        AcquireSRWLockExclusive(&motion_lock);
        target_window.store(window, std::memory_order_relaxed);
        clear_motion_state();
        focus_generation_counter.fetch_add(1, std::memory_order_release);
        ReleaseSRWLockExclusive(&motion_lock);
    }
    return start_focus_monitor();
}

bool has_received_motion()
{
    return received_motion.load(std::memory_order_relaxed);
}

std::uint64_t focus_generation()
{
    return focus_generation_counter.load(std::memory_order_acquire);
}
}
