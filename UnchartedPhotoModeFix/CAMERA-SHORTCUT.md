## Camera shortcut

The default binding is **L**. Change it under **Camera > Standard / modded camera shortcut**, or reset it to L. Keyboard and the five standard mouse buttons work; additional mouse buttons can use a keyboard assignment in your mouse software. Known Photo Studio and ReShade conflicts display a warning and still allow the binding. Game and external bindings may also overlap.

- During a modded action camera, press once for its standard view and again to return smoothly to your saved modded view. Automatic return is enabled by default at 10 seconds; you can disable it or choose 15 or 30 seconds.
- During standard exploration/gameplay, press for a smooth low rear three-quarter close view. It holds for 7 seconds and returns; another press returns early. Entering a ledge, aim, interaction, cutscene or Photo Mode cancels this temporary view so the new camera takes over.
- During a cutscene, hold for 1.7 seconds to bring in a low rear three-quarter view following Chloe's animated hips. The camera moves and rotates with her hips to stay behind her when she turns. Release to restore the current authored shot. Playback and audio continue. Missing supported tracking leaves the authored camera intact.

Rapid taps within 350 ms and held-key repeats cannot queue shots or stack timers. ReShade editing, Photo Mode and focus changes suppress ordinary shortcut presses. The binding and timer preferences survive restarts; temporary views do not.

## Native ownership and maintenance

The render thread owns Controls, Toggle and CutsceneHold. The native adapters consume atomic weights/requests; camera math runs in the existing native callbacks. The shortcut never enters Photo Mode, pauses an actor, changes a cinematic clock, seeks audio, spawns a worker or writes a final rendered camera.

camera_curve_transition.hpp remembers fresh native curve records, keyed by controller/owner generation and settings, to restore an already-active ledge or lockpick. Only the existing profile's 19 scalar fields are rewritten. Yaw, focus, target, aiming offset and sway blend to the native endpoint. At weight 1 existing endpoints stay exact. Interaction profiles retain their native collision and blending path.

exploration_camera.hpp whitelists the six native standard Strafe settings resolved from sidbase.bin: default, close, interior, extra-close, combat and combat-grass. It also requires current Move, no pending player state, inactive cinematic/movie state, no Photo Mode, no map/phone/lever interaction, one generation-valid standard controller, and supported Chloe ownership. Animated, Zoom, Edge, unknown or competing camera contributors reject entry. Each present validates the temporary shot; each curve query rechecks the current camera identity/player state and cinematic state. New action cameras cannot inherit the shot. No stale controller pointer is dereferenced.

The exploration view uses CompactOrbit's existing similarity transform around the native focus, with a separately supplied root-local profile. Both eye/target and inverse-arc candidates receive the same transform. The 0.4-second entry, 7-second hold and 0.55-second return do not change manual pan, lens or collision. The supplied screenshot is a composition reference, not a measured camera export.

The cutscene hold changes only the input pose passed to the existing guarded CameraControlAnimated consumer. pelvis_snapshot.hpp is the shared native targPelvis reader used by both ledge following and cutscene following. It validates the original 651-joint Chloe rig, locator/cache publication and generations. The eye and target offsets both use the current animated pelvis position and world orientation, rather than the actor root heading. A cutscene can turn the pelvis while leaving the root unchanged. Invalid orientation returns the authored shot instead of guessing a rear direction. Pose input, source actor, native timeline and lens stay unchanged. Release removes the override on the next rendered callback. Unsupported/missing rigs or cinematic state preserve the authored shot; final scene coverage and appearance need gameplay acceptance.

No background reader or allocation runs continuously for the temporary views. The exploration guard runs only during a requested shot; the cutscene pelvis reader runs only while its hold is active. Fixed-size caches remain bounded. No 1% low improvement is inferred from offline checks.

## Recorder protocol

ChloeCameraSwitchTelemetry is a 56-byte v1 read-only data export: magic 0x315753434F4C4843, version/size, then uint32 sequence, key, standard, timed, seconds, modded weight (0..1000), remaining milliseconds, switch count, exploration flag, and cutscene weight (0..1000). An odd or changed sequence is unavailable, never replayed. The configured binding is not a keyboard log. Existing action-camera prefix offsets 44/48/64/72/80 remain unchanged.

The installed recorder loads shared PlaybackResearch scripts afresh per capture. camera_switch_telemetry.py resolves the optional PE export; older builds remain supported. Reports include shortcut state, temporary close-view transitions, cutscene follow and time-aligned samples. A game restart is required after addon replacement; sampler executable-section comparison rejects old loaded code against a new on-disk DLL.

## Reproduce

Run tests/run_camera_switch_tests.ps1, tests/run_action_camera_tests.ps1 and tests/run_interaction_camera_tests.ps1 with the supported local executable and LLVM-MinGW. These use isolated fixture memory and the existing real hook relay, not the running game. Run the recorder's test_camera_switch_telemetry, test_recorder_timeline, test_recorder_messages, test_native_timing_capture and test_presentmon_capture modules. Build the Photo addon with -PerformanceCapture and retain its exact linker map in the immutable source seal.

Historical 1.0.13 counts (not rerun for 1.0.14): 2,866 shortcut/UI/persistence/hold checks; 11,768 exploration guard/timer/handoff checks; 449,181 action checks plus signature-failure scenarios and 1,100 real-relay checks; 360,011 interaction/cutscene checks in both stub and real-relay runs; 32 recorder tests. Source fixture checks are not live scene or final visual acceptance.
