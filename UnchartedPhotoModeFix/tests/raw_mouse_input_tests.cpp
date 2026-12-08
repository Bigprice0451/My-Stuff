// Isolated executable testing the production translation unit. Controlled API
// providers replace desktop reads/event delivery; its listener uses a real
// private Windows message queue. A final passive smoke test registers/unhooks
// the native WinEvent listener with no target window. No windows, input, IAT
// edits, or game processes are involved. See run_raw_mouse_tests.ps1.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <reshade.hpp>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>

HWND WINAPI test_foreground_window();
SHORT WINAPI test_async_key_state(int);
HWINEVENTHOOK WINAPI test_set_win_event_hook(DWORD, DWORD, HMODULE, WINEVENTPROC, DWORD, DWORD, DWORD);
BOOL WINAPI test_unhook_win_event(HWINEVENTHOOK);
BOOL WINAPI test_get_message(LPMSG, HWND, UINT, UINT);
DWORD WINAPI test_window_thread_process_id(HWND, LPDWORD);

#define GetForegroundWindow test_foreground_window
#define GetAsyncKeyState test_async_key_state
#define SetWinEventHook test_set_win_event_hook
#define UnhookWinEvent test_unhook_win_event
#define GetMessageW test_get_message
#define GetWindowThreadProcessId test_window_thread_process_id
#include "../src/raw_mouse_input.cpp"
#undef GetForegroundWindow
#undef GetAsyncKeyState
#undef SetWinEventHook
#undef UnhookWinEvent
#undef GetMessageW
#undef GetWindowThreadProcessId

namespace
{
const HWND game_window = reinterpret_cast<HWND>(0x1111);
const HWND other_window = reinterpret_cast<HWND>(0x2222);
const HWINEVENTHOOK fake_hook = reinterpret_cast<HWINEVENTHOOK>(0x3333);
constexpr UINT focus_message = WM_APP + 100;
std::atomic<HWND> fake_foreground = game_window;
std::atomic<bool> physical_rmb = false;
std::atomic<WINEVENTPROC> event_callback = nullptr;
std::atomic<DWORD> event_thread = 0;
std::atomic<unsigned> events_completed = 0;
std::atomic<bool> unhooked = false;
std::atomic<bool> native_registration = false;
std::atomic<HWINEVENTHOOK> registered_hook = nullptr;
std::function<void()> during_poll;
std::function<void()> during_raw_read;
std::function<void()> during_foreground_query;
std::atomic<unsigned> checks = 0;

void check(bool condition, const char *message)
{
    ++checks;
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

void check_delta(raw_mouse::Delta value, LONG x, LONG y, const char *message)
{
    check(value.x == x && value.y == y, message);
}

template <typename Predicate>
void wait_for(Predicate predicate, const char *message)
{
    const ULONGLONG deadline = GetTickCount64() + 3000;
    while (!predicate() && GetTickCount64() < deadline)
        Sleep(1);
    check(predicate(), message);
}

UINT WINAPI original_raw_read(HRAWINPUT handle, UINT, LPVOID data, PUINT, UINT)
{
    if (during_raw_read)
    {
        auto action = std::move(during_raw_read);
        during_raw_read = {};
        action();
    }
    *static_cast<RAWINPUT *>(data) = *reinterpret_cast<const RAWINPUT *>(handle);
    SetLastError(0x1234);
    return sizeof(RAWINPUT);
}

void packet(LONG x, LONG y, USHORT buttons = 0, USHORT flags = 0)
{
    RAWINPUT source{}, destination{};
    source.header.dwType = RIM_TYPEMOUSE;
    source.header.dwSize = sizeof(RAWINPUT);
    source.data.mouse.usFlags = flags;
    source.data.mouse.usButtonFlags = buttons;
    source.data.mouse.lLastX = x;
    source.data.mouse.lLastY = y;
    UINT bytes = sizeof(destination);
    const UINT result = raw_mouse::observe_raw_input(reinterpret_cast<HRAWINPUT>(&source), RID_INPUT,
        &destination, &bytes, sizeof(RAWINPUTHEADER));
    check(result == sizeof(RAWINPUT) && GetLastError() == 0x1234,
        "Raw observer preserves API result and last error");
    check(std::memcmp(&source, &destination, sizeof(source)) == 0, "Raw observer preserves packet bytes");
}

void reset(bool rmb = false)
{
    fake_foreground.store(game_window);
    physical_rmb.store(rmb);
    during_poll = during_raw_read = during_foreground_query = {};
    AcquireSRWLockExclusive(&raw_mouse::motion_lock);
    raw_mouse::target_window.store(game_window);
    raw_mouse::clear_motion_state();
    ReleaseSRWLockExclusive(&raw_mouse::motion_lock);
}

void post_focus(HWND window)
{
    const unsigned before = events_completed.load();
    fake_foreground.store(window);
    check(PostThreadMessageW(event_thread.load(), focus_message, reinterpret_cast<WPARAM>(window), 0) != FALSE,
          "Post event to isolated listener queue");
    wait_for([before] { return events_completed.load() > before; }, "Listener processed foreground event");
}
}

HWND WINAPI test_foreground_window()
{
    const HWND sampled = fake_foreground.load();
    if (during_foreground_query)
    {
        auto action = std::move(during_foreground_query);
        during_foreground_query = {};
        action();
    }
    SetLastError(0x5678);
    return sampled;
}

DWORD WINAPI test_window_thread_process_id(HWND window, LPDWORD process)
{
    if (window != game_window && window != other_window) return 0;
    *process = GetCurrentProcessId();
    return GetCurrentThreadId();
}

SHORT WINAPI test_async_key_state(int key)
{
    check(key == VK_RBUTTON, "Only RMB is polled");
    const bool unlocked = TryAcquireSRWLockExclusive(&raw_mouse::motion_lock) != FALSE;
    check(unlocked, "GetAsyncKeyState is outside motion_lock");
    if (unlocked) ReleaseSRWLockExclusive(&raw_mouse::motion_lock);
    const bool sampled = physical_rmb.load();
    if (during_poll)
    {
        auto action = std::move(during_poll);
        during_poll = {};
        action();
    }
    return sampled ? static_cast<SHORT>(0x8000) : 0;
}

HWINEVENTHOOK WINAPI test_set_win_event_hook(DWORD minimum, DWORD maximum, HMODULE module,
    WINEVENTPROC callback, DWORD process, DWORD thread, DWORD flags)
{
    check(minimum == EVENT_SYSTEM_FOREGROUND && maximum == EVENT_SYSTEM_FOREGROUND && module == nullptr &&
          process == 0 && thread == 0 && flags == WINEVENT_OUTOFCONTEXT,
          "Listener requests only out-of-context foreground events including other processes");
    event_callback.store(callback);
    event_thread.store(GetCurrentThreadId());
    const HWINEVENTHOOK hook = native_registration.load() ?
        SetWinEventHook(minimum, maximum, module, callback, process, thread, flags) : fake_hook;
    registered_hook.store(hook);
    return hook;
}

BOOL WINAPI test_unhook_win_event(HWINEVENTHOOK hook)
{
    check(hook == registered_hook.load() && GetCurrentThreadId() == event_thread.load(),
          "Listener unhooks on its registering thread");
    unhooked.store(true);
    return native_registration.load() ? UnhookWinEvent(hook) : TRUE;
}

BOOL WINAPI test_get_message(LPMSG message, HWND window, UINT minimum, UINT maximum)
{
    const BOOL result = GetMessageW(message, window, minimum, maximum);
    if (result > 0 && message->message == focus_message)
    {
        event_callback.load()(fake_hook, EVENT_SYSTEM_FOREGROUND,
            reinterpret_cast<HWND>(message->wParam), 0, 0, 0, GetTickCount());
        events_completed.fetch_add(1);
        message->message = WM_NULL;
    }
    return result;
}

int main()
{
    raw_mouse::original_read = &original_raw_read;
    reset();
    check(raw_mouse::start_focus_monitor(), "Start isolated event listener");
    wait_for([] { return raw_mouse::focus_monitor_state.load() == 2; }, "Listener ready");
    const DWORD listener_id = event_thread.load();
    check(listener_id != GetCurrentThreadId(), "Listener is independent of consumer thread");
    HANDLE listener = OpenThread(SYNCHRONIZE, FALSE, listener_id);
    check(listener != nullptr, "Observe isolated listener termination");

    reset();
    raw_mouse::consume(true);
    packet(10, 20);
    check_delta(raw_mouse::consume(true), 0, 0, "Released RMB blocks movement");
    packet(3, 4, RI_MOUSE_RIGHT_BUTTON_DOWN);
    packet(5, 6);
    packet(7, 8, RI_MOUSE_RIGHT_BUTTON_UP);
    physical_rmb.store(false);
    check_delta(raw_mouse::consume(true), 15, 18, "Accepted motion drains after button-up in packet order");
    packet(9, 10);
    check_delta(raw_mouse::consume(true), 0, 0, "Button-up blocks later motion");

    reset(true);
    raw_mouse::consume(true);
    for (int index = 0; index < 100; ++index) packet(2, -3);
    check_delta(raw_mouse::consume(true), 200, -300, "Many raw packets retain their total displacement");
    packet(200, -300);
    check_delta(raw_mouse::consume(true), 200, -300, "One packet has the same displacement as a batch");
    packet(std::numeric_limits<LONG>::max(), std::numeric_limits<LONG>::min());
    check_delta(raw_mouse::consume(true), 32768, -32768, "Motion sum remains bounded");
    packet(100, 100, 0, MOUSE_MOVE_ABSOLUTE);
    check_delta(raw_mouse::consume(true), 0, 0, "Absolute packets remain excluded");

    reset();
    raw_mouse::consume(true, false);
    packet(11, -12);
    check_delta(raw_mouse::consume(true, false), 11, -12, "Optional RMB gate remains supported");

    reset(true);
    raw_mouse::consume(true);
    packet(100, 200);
    const auto menu_generation = raw_mouse::focus_generation();
    raw_mouse::consume(false);
    raw_mouse::consume(false);
    check(raw_mouse::focus_generation() == menu_generation,
          "Repeated menu/collection disable never invalidates the focus generation");
    check(!raw_mouse::collecting && !raw_mouse::right_button_down,
          "Menu disable clears collection and held button");
    raw_mouse::consume(true);
    check_delta(raw_mouse::consume(true), 0, 0, "Menu disable discarded pending movement");

    reset(true);
    raw_mouse::consume(true);
    packet(300, 400);
    const auto before_focus_loss = raw_mouse::focus_generation();
    // No consume/present callback occurs between focus loss and the assertions.
    post_focus(other_window);
    check(raw_mouse::focus_generation() == before_focus_loss + 1,
          "Focus loss advances hotkey invalidation even without frame updates");
    AcquireSRWLockExclusive(&raw_mouse::motion_lock);
    const bool cleared = !raw_mouse::collecting && !raw_mouse::right_button_down &&
        raw_mouse::pending.x == 0 && raw_mouse::pending.y == 0;
    ReleaseSRWLockExclusive(&raw_mouse::motion_lock);
    check(cleared, "Foreground event alone clears stale held RMB and pending motion");
    physical_rmb.store(false); // Release outside the game without a raw button-up packet.
    post_focus(game_window);
    check(raw_mouse::focus_generation() == before_focus_loss + 1,
          "Foreground return preserves the focus-loss token");
    raw_mouse::consume(true);
    packet(20, 30);
    check_delta(raw_mouse::consume(true), 0, 0, "Off-game RMB release is resynchronized on return");
    packet(20, 30, RI_MOUSE_RIGHT_BUTTON_DOWN);
    check_delta(raw_mouse::consume(true), 20, 30, "Fresh RMB works after focus recovery");

    reset(true);
    during_poll = [] { packet(0, 0, RI_MOUSE_RIGHT_BUTTON_UP); };
    raw_mouse::consume(true);
    packet(4, 5);
    check_delta(raw_mouse::consume(true), 0, 0, "New raw up beats an older down poll");
    reset(false);
    during_poll = [] { packet(0, 0, RI_MOUSE_RIGHT_BUTTON_DOWN); };
    raw_mouse::consume(true);
    packet(4, 5);
    check_delta(raw_mouse::consume(true), 4, 5, "New raw down beats an older up poll");

    reset(true);
    during_poll = [] { raw_mouse::foreground_changed(fake_hook, EVENT_SYSTEM_FOREGROUND,
        other_window, 0, 0, 0, 0); };
    raw_mouse::consume(true);
    check(!raw_mouse::collecting && !raw_mouse::right_button_down, "Focus reset invalidates an in-flight key poll");
    reset(true);
    during_foreground_query = [] { raw_mouse::foreground_changed(fake_hook, EVENT_SYSTEM_FOREGROUND,
        other_window, 0, 0, 0, 0); };
    raw_mouse::consume(true);
    check(!raw_mouse::collecting, "Focus reset invalidates an in-flight foreground query");

    reset(true);
    raw_mouse::consume(true);
    during_raw_read = [] {
        raw_mouse::foreground_changed(fake_hook, EVENT_SYSTEM_FOREGROUND, other_window, 0, 0, 0, 0);
        raw_mouse::consume(true);
    };
    packet(50, 60, RI_MOUSE_RIGHT_BUTTON_DOWN);
    check_delta(raw_mouse::consume(true), 0, 0, "Pre-transition raw read cannot enqueue into a new collection epoch");

    reset(true);
    const auto before_detach = raw_mouse::focus_generation();
    during_poll = [] { raw_mouse::detach(); };
    raw_mouse::consume(true);
    check(!raw_mouse::collecting && raw_mouse::target_window.load() == nullptr,
          "Detach invalidates an in-flight poll without stopping the listener");
    check(raw_mouse::focus_monitor_state.load() == 2, "Listener survives runtime detach");
    check(raw_mouse::focus_generation() == before_detach + 1, "Detach invalidates game-thread hotkeys");

    // Exercise the actual attach lifecycle with a mocked same-process HWND and
    // an already-installed observer, so these checks cannot touch a real IAT.
    raw_mouse::installed = true;
    check(raw_mouse::attach(game_window), "Attach after runtime recreation");
    const auto attached_generation = raw_mouse::focus_generation();
    check(attached_generation == before_detach + 2, "New runtime target advances focus generation");
    check(raw_mouse::attach(game_window), "Repeated attach to the same target succeeds");
    check(raw_mouse::focus_generation() == attached_generation, "Same target attach preserves focus generation");
    check(raw_mouse::attach(other_window), "Replace the simulated target window");
    check(raw_mouse::focus_generation() == attached_generation + 1, "Target replacement advances focus generation");
    raw_mouse::detach();

    check(PostThreadMessageW(listener_id, WM_QUIT, 0, 0) != FALSE, "Stop only the isolated listener");
    check(WaitForSingleObject(listener, 3000) == WAIT_OBJECT_0, "Listener exits without game/UI interaction");
    CloseHandle(listener);
    check(unhooked.load() && raw_mouse::focus_monitor_state.load() == -1, "Listener shutdown fails closed");
    reset(true);
    raw_mouse::consume(true);
    check(!raw_mouse::collecting, "An unavailable listener disables mouse collection");

    // Exercise real Windows registration and same-thread unhook without a
    // target HWND, generated desktop events, or any foreground manipulation.
    raw_mouse::detach();
    raw_mouse::focus_monitor_state.store(0);
    native_registration.store(true);
    unhooked.store(false);
    check(raw_mouse::start_focus_monitor(), "Start native passive registration smoke test");
    wait_for([] { return raw_mouse::focus_monitor_state.load() != 1; }, "Native registration completed");
    check(raw_mouse::focus_monitor_state.load() == 2 && registered_hook.load() != nullptr,
          "Windows accepted out-of-context foreground registration");
    const DWORD native_id = event_thread.load();
    listener = OpenThread(SYNCHRONIZE, FALSE, native_id);
    check(listener != nullptr, "Observe native listener termination");
    check(PostThreadMessageW(native_id, WM_QUIT, 0, 0) != FALSE, "Stop isolated native listener");
    check(WaitForSingleObject(listener, 3000) == WAIT_OBJECT_0, "Native listener stopped");
    CloseHandle(listener);
    check(unhooked.load(), "Native WinEvent hook released by its owning thread");
    std::printf("PASS: %u isolated raw-input/focus checks, including native WinEvent registration; "
                "no game input or desktop focus changes.\n", checks.load());
    return 0;
}
