# Cutscene Space shortcut and stable Photo Studio layout

## Shortcut contract

`[PhotoMode] CutsceneSpaceAction=1` selects the opt-in Photo shortcut.
The legacy SpaceOpensPhotoModeInCutscenes bool is migrated when no mode is saved.
Mode 2 enters real Photo Mode with menus hidden; these actions are mutually exclusive.
See CUTSCENE-PAUSE.md for ownership, persistence, menu hiding and native exit.
The checkbox is at the top of Photo Studio. A fresh Space press outside Photo
Mode, during a known active cinematic, feeds the game's existing entry request.
Native Photo entry pauses the scene. Holding that opening press cannot resume
it: the existing playback key policy requires release and a subsequent press.
F6 and ordinary Photo Space playback retain their existing behavior. In a
hidden pause session, Space instead exits to the cutscene camera and resumes.

`native_cutscene_photo_key.hpp` owns the adapter. Its request is prepared by the
existing native Photo update callback, inside its pre-original authorization
scope. A thread-local flag exists only until the original update returns.
It is consumed once by either of PhotoUpdate's two entry input queries. No
worker invokes a native entry function, changes PhotoActive, or touches pause
counters. Native eligibility and normal entry/exit continue unchanged.

The adapter verifies the supported executable through the host's hash gate,
then checks the input predicate prologue at `1837CD0`, entry query calls at
`C14C04` and `C14CB2`, eligibility call at `C151EF` and native entry call at
`C15217`. Only return addresses `C14C09` and `C14CB7` can consume its request.
All addresses are relative to the supported tll.exe; see PHOTO-MODE-NATIVE.md
for the exact executable. A guard failure leaves the checkbox unavailable.

The original input predicate always runs with its original arguments. Other
callers take a cheap branch with no added memory query or cinematic snapshot.
The heavier existing cinematic-state reader runs only on a fresh eligible
press or a bounded retry of that same held press. Since 1.0.10, unknown state
can be retried for less than 100 ms to tolerate native scene-slot publication.
No entry occurs unless a new read confirms an active cinematic. Known gameplay,
release, action changes, the deadline, native menus, the ReShade overlay and
lost foreground input cancel the retry. An accepted request still expires
with its native update and cannot replay after native eligibility refusal. Held keys after option/focus changes
require release. The movie detector does not make a prerecorded video into a
3D scene: native eligibility remains authoritative.

## Layout contract

The former `Panel::observe_panel` clamped position and size every frame after
ReShade had already begun the window. At screen edges it fought dragging and
changed established content/clip rectangles mid-layout. It is now a read-only
geometry observation using `photo_studio_layout.hpp`. The user and ImGui own
size, position and font scale. Deliberate resizing still works normally.

ReShade 6.8's registered-overlay callback runs inside a host-owned Begin/End;
there is no per-window docking flag argument in that public registration API.
The supported ImGui IO setting `ConfigDockingWithShift=true` therefore makes
docking deliberate throughout that ReShade context. Ordinary dragging moves
panels; Shift-drag docks. Existing dock groups and saved layouts are preserved.
No binary patch, internal ImGui layout access or ReShade.ini rewrite is used.

## Verification and recovery

- `tests/run_cutscene_photo_key_tests.ps1`: actual MinHook fixture checks,
  including both native call sites, thread isolation, unchanged native F6,
  menu/focus/held-key rejection and the real paused-entry playback key policy.
- `tests/run_photo_playback_runtime_tests.ps1`: 219 existing playback checks.
- `tests/photo_studio_layout_fixture.cpp`: the same production observer runs
  against actual ReShade 6.8 in the isolated hidden D3D12 package host. 71 checks
  cover edge/corner/offscreen placement, content width, unchanged font size,
  preserved dimensions, deliberate resizing and Shift docking configuration.
  `Test-Package.ps1` builds and runs this fixture outside the installed game.
- `tests/run_reshade_imgui_abi_tests.ps1`: vector-return compatibility at the
  actual MSVC/MinGW API boundary. Keep all by-value vectors behind that bridge.

Fixtures are distinct from live visual acceptance. Record the user's in-game
shortcut/drag result in RELEASE-1.0.5 and the release verification record.
The prior accepted personal binary and INI are backed up under the game's
`ChloeAddon-Backups/20260920-shortcut-layout`. Close the game before restoring
that binary. Turning off the shortcut restores ordinary cutscene Space input.
