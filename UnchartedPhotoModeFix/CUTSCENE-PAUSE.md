# Cutscene pause with menus hidden

[PhotoMode] CutsceneSpaceAction is one authoritative saved enum: 0=off,
1=ordinary Photo Mode, 2=hidden Photo pause. The two UI checkboxes are mutually
exclusive; both can be off. Missing/invalid values migrate the old
SpaceOpensPhotoModeInCutscenes setting. Saving mirrors that legacy boolean for
rollback. F6 continues to use ordinary native Photo Mode.

## Native session, audio and camera ownership

The earlier F0AA50 test paused simulation clocks directly. The user confirmed
that audio continued and became desynchronized. That implementation and its
independent clock lease have been removed. Do not restore it as an audio fix.

The replacement is in src/native_cutscene_photo_key.hpp. A fresh Space in an
eligible cutscene supplies input only to PhotoUpdate's two native entry queries
(C14C09/C14CB7). Native eligibility and C193A0 perform actual entry, including
pause ownership, audio state and the original camera. The existing ClockManager
Photo ownership predicates remain responsible for the second pause/audio owner.
No PhotoActive flags, clocks, audio voices, camera transforms or menu globals are
fabricated by the shortcut.

For a hidden entry, the adapter supplies one native H query at C15F3C while the
Photo UI is visible. Native H processing closes the actual menu controller;
later H presses work normally. If that query is unavailable during entry, it is
retried in a subsequent owned update. ReShade is not opened by the shortcut.
The user can move the free camera, press H for native options or Home for the
add-on. The entry press must be released before Space can resume.

Space during this owned session requests normal Photo exit. A second guarded
hook calls the original C17B00 availability routine, preserving its outputs and
side effects, then returns false only at PhotoUpdate's C151F4 return address for
this explicit exit request. PhotoUpdate takes its normal C15220 exit call.
The existing exit guard can defer that call while rewind/overrides drain; native
teardown restores the cutscene camera and audio. This avoids the native escape
confirmation dialog. A refused exit keeps the session and accepts a fresh retry.
Space exits this owned session instead of toggling free-camera playback.
All regular tools, including poses, expressions, lighting, camera controls and
Tab rewind, remain available. Other Photo sessions retain their existing behavior.

Ownership is established only after observed native entry and cleared after
observed exit. A simultaneous real F6 wins and remains ordinary Photo Mode.
Turning hidden pause off relinquishes its exit-on-Space ownership on the next
native update, without exiting Photo Mode, changing its paused state, opening
menus or moving the camera. With both options off, ordinary Space pause/resume
keeps the current Photo camera. A pending exit is also cancelled if the option
changes before its native availability query. Re-enabling hidden pause does not
adopt an already-open ordinary session; it applies on the next new entry. Menus, overlay input and
focus changes require a fresh key press. Requests are thread-local and expire
with the native update. Unrelated query/availability callers pass through.
Both MinHook sites install transactionally behind exact bytes and the host's
supported-executable SHA check; failed activation retains pinned trampolines
with the ready gate closed. There are no idle cinematic scans or clock reads.

## Validation and recovery

tests/run_cutscene_photo_key_tests.ps1 exercises both real MinHook detours in
an isolated native-shaped image: fresh/held keys, focus, menus, caller/thread
isolation, actual versus rejected entry, one-time UI hide, manual F6 priority,
mutual exclusion, normal exit request, refused exit, ownership retirement,
both-off handoff, pending-exit cancellation and no adoption of ordinary sessions.
The existing Photo playback and exit-guard fixtures cover their shared lifecycle.
These checks do not establish live audio or visual acceptance. Test repeated
pause/resume during dialogue, camera movement then Space return, H/Home options,
normal F6, saved restart settings and forced/normal exits in the game.

Source and prior binaries are recoverable in staging
Backups/2026-09-20-Before-Hidden-Cutscene-Pause. Game installation requires the
process closed and a dated installed binary/INI backup. Preserve all user saves,
libraries and the companion Gear add-on. The public 1.0.5 package remains the
published release until the corrected candidate passes live acceptance.

