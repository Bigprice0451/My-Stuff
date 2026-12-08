# Photo Mode and action-camera integration

The supported target is Lost Legacy `tll.exe`, SHA-256
`D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A`.
All addresses below are RVAs. Adapters require the existing verified-image gate
and their own byte/type guards. Unknown builds fail closed; do not port by merely
changing the executable hash. No game archive, shader or texture is rewritten.

## Settings ownership

`native_photo_options.hpp` samples native settings after PhotoUpdate and sends
bounded, epoch-tagged commands from the UI to the next owned native callback.
`photo_options_ui.hpp` never writes game memory itself. Commands are discarded
on Photo Mode exit, level/config changes, or loss of the current camera. Native
page permissions are checked before applying an update. The existing camera
adapter owns lens restoration. The native engine retains exit restoration.

Do not hold `native_photo_callback::Scope` or `Action` across the original
PhotoUpdate: it can wait for other scheduled native work. Synchronization uses
separate short scopes before and after that call.

The 19 mapped options cover DOF/focus/strength, lens, visibility, filters,
frame/logo, brightness, grain, vignette, sharpness, chromatic aberration,
saturation and motion blur. Units and dirty flags are centralized in the
adapter. In particular, vignette UI values are floats, focus is a SmoothValue,
and the selected frame and loaded frame are different fields. Per-control
Reset restores entry settings; FOV/roll use the native SmoothValue entry default.
The native localization function provides frame/filter names.

## NPC-only visibility

`native_photo_npc_visibility.hpp` adapts the native visibility callback at
C168B0. Native category 5 hides all actors; our additional category uses native
category 0 for Chloe and her owned ProcessLimb attachments, category 5 otherwise.
It resolves the current player handle with its generation and validates the
ProcessLimb vtable/type before reading its owner handle. This preserves hair,
braid and necklace without keeping unrelated NPC parts. An unavailable player
fails visible. Native restoration phases pass through unchanged. No mesh list
or ownership pointers are modified.

## Depth of field

`native_photo_dof.hpp` hooks frame setup at 147C80 and calls the original first.
The original renderer could leave frame DOF disabled even when Photo Mode's
request, strength, focus/aperture and post-process pass were valid. The observed
failing case had native DOF on, focus 0.5 m, strength 1, aperture 0.1015315,
20 mm focal length and post mask 7, yet frame byte 109D8 was zero.

The adapter reconciles only a current Photo Mode frame. `photo_dof_policy.hpp`
requires the DOF post pass, finite supported optics and nonzero requested
strength. It copies current Photo Mode focus/aperture into the completed frame
and sets its final DOF enable byte. User-off/zero strength disable it. Outside
Photo Mode, original behavior is untouched. No frame pointer is retained and
no global graphics preference is forced. This follows the current render camera
rather than a single native/free-camera controller.

## Full-width ultrawide frames

`native_photo_frames.hpp` hooks 16C4F40 only for the native frame draw call
returning to C2236B. Other callers, including the logo and HUD, pass through.
The loaded frame index, config generation, viewport and exact native quad shape
are validated. The loaded index is 3EC26A0, not pending selection 3EC2680.

The original art is 1920 x 1080, mapped on a native 1280 x 720 quad. Profiles in
`photo_frame_layout.hpp` split that quad into texture strips, keeping decorative
sides at their original proportions and extending appropriate middle areas.
Phone, Paw, character stickers and other profiles have individual split points.
Paper and Henna use paired reflected strips to extend patterned borders while
retaining every original portion. Solid film bars need no correction. Vertex
colors, other attributes and texture/context ownership stay native; only x/UV
coordinates change. Batched contexts are rejected because the native batch has
a limited quad capacity. Supported wide aspects are greater than 16:9 through
4:1; standard, unknown or invalid cases retain the original draw.

No AI artwork or replacement image is required or distributed. The toggle is
`[PhotoMode] FitFramesToUltrawide=0` by default and saves immediately. Reset turns
it off. The original appearance returns immediately when disabled.

## Shared repeated-recentering switch

`native_camera_recenter.hpp`, its offsets header and assembly shim intercept
the Strafe::Prepare automatic-alignment gate at 7790D3. Manual camera input at
77B4F0 has already run. The shim covers player 0's Edge controller and exactly
the ordinary lockpick, Sri-den lockpick and ledge-hang Strafe settings IDs from
`lockpick_camera_profile.hpp`. Zoom/aiming and unknown controllers pass through.

When opted in, it branches to the engine's existing automatic-alignment-disabled
cleanup at 779E79. That resets the automatic orbit and vertical spring states,
then allows ordinary smoothing, orbit evaluation, collision and publication.
It does not freeze a camera transform or modify global auto-alignment switches.
Activation/initial positioning at 773680 is untouched. Disabling the preference
uses the original trampoline immediately. The no-call shim preserves flags,
scratch registers and all SIMD state; a native fixture exercises its real
MinHook path. Keep the state-offset header and C++ layout assertions aligned.

The shared preference is `[ActionCamera] DisableAutomaticRecentering=0` by
default, exposed as "Keep my camera angle after entering" in Camera. It is
independent of the three initial-framing preferences and excludes aiming.

## Build, test and recover

`build.ps1 -CompileOnly` builds without invoking tests. The regular build also
runs `tests/run_photo_options_tests.ps1`, which exercises settings/ownership,
render hooks, frame geometry and the real recentering shim on native-shaped
isolated memory. The existing action-camera suite covers retained camera
behavior, and `run_reshade_imgui_abi_tests.ps1` checks the overlay ABI.
These fixtures do not prove visual gameplay; record actual in-game acceptance
separately. Release packaging also requires the isolated ReShade/D3D12 host.

Close the game before replacing a loaded add-on and retain a dated binary/source
backup. New switches are opt-in; they can be disabled independently in the UI or
INI. Recover a previous binary with the game closed without replacing personal
settings, saves, libraries, companion components or other mods. Public builds
must preserve their reviewed catalog labels, public defaults and metadata;
shared native code is identical to the personal build.
