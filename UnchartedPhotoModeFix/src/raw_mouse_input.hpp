#pragma once

#include <Windows.h>
#include <cstdint>

namespace raw_mouse
{
struct Delta { LONG x = 0; LONG y = 0; };

// Observe the main executable's named GetRawInputData import. This module must
// remain pinned for the process lifetime, as the camera's engine callbacks do.
// Also starts one passive foreground-event thread for the process lifetime.
// Mouse collection waits until that listener is ready; registration failure
// disables collection. No raw-input registrations, messages, packets, cursor
// state, window focus, or other modules are modified.
bool attach(HWND window);
// Stop collecting during runtime recreation; both passive observers stay pinned.
void detach();
// The game update is the only consumer. enabled means Photo Mode owns input,
// independent of RMB. Raw packet order gates RMB; accepted motion drains even
// after button-up. Disabling for a menu/focus change discards queued motion.
// The foreground listener clears stale buttons even if game updates stop.
Delta consume(bool enabled, bool require_right_button = true);
bool has_received_motion();
// Changes on an observed away-from-target foreground event, detach, or target
// replacement. Routine consume(false)/menu resets do not change it. Compare
// tokens, not their numeric difference: several events can occur between frames.
// The game thread must invalidate its own hotkey policies when this changes;
// the event thread never touches those policies or calls engine functions.
std::uint64_t focus_generation();
}
