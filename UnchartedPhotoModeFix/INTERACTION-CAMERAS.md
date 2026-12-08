# Optional interaction cameras

Open Home -> Photo Studio -> Camera -> Interaction cameras. Map writing, phone photos and shrine levers have independent saved checkboxes.
They default off. The indoor lever can follow the native composition or place
Chloe on the left/right; the outdoor spigot uses the centered reference view.
Turning an option off restores the native view. Photo Mode keeps its own camera.

## Symbol-inspection camera retired, September 21 (release 1.0.8)

Magnifying-glass symbol inspections always use the game's native camera.
The checkbox, configuration member, INI read/write, request parameter, selection
branch, framing profile and Zoom displayed-pose detour are removed. Existing
`[InteractionCamera] SymbolRearView=1` values are ignored; no INI editing is needed.
The other camera settings and all personal saves are preserved. There is no hook
at 0x79F260, even when every remaining interaction option is enabled.

Tests verify the original inspection entry bytes remain untouched with actual
MinHook, and that Inspect states do not select any remaining profile. Native
outputs and controller bytes remain unchanged through manual pan at 30/60/120/144
FPS. The historical inspection experiments below are retired evidence only.
Telemetry still observes native interaction/camera state; it never activates a
camera override. Immutable pre-removal source remains in the 1.0.7 workspace.

## Crouch camera retired, September 21

At the user's request, ordinary crouching and tunnel traversal always use the
game's native camera. The custom checkbox, configuration member, request flag,
locomotion selector and framing profile have been removed from both editions.
An existing `[InteractionCamera] TunnelRearView=1` key is ignored; users do not
need to edit or delete their INI. Saved files remain intact for rollback. Map,
phone, lever, ledge, lockpicking and aiming controls remain available.

The earlier crouch recordings are retained as native-output regression cases.
The historical notes below explain previous repairs; they do not enable or
describe a current crouch option. No custom crouch adjustment is compiled.

## Supported evidence and selection

This adapter targets the same supported Steam Lost Legacy executable as the
existing action cameras, SHA256
`D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A`.
Instruction guards and native owner/generation checks fail closed.

| Interaction | Required native state | Reference capture, September 20, 2026 |
| --- | --- | --- |
| Writing on the map | Move `E1939F43`, enabled gesture-1 layer, resolved clip `F252D9F9` (`chloe-map-sketch`) | `193859-262-a41c63`, held view at 33.58 seconds |
| Indoor shrine reset lever | Script `25D76468`, enabled base clip `807B0362` | Native `190912-949-1d8696`; right composition `191136-247-01124d`, left composition `191344-016-137eaa` |
| Outdoor spigot lever | Script, base clip `778714AA`, Animated controller owned by Chloe | `192312-927-bb53bf`, held view at 26.14 seconds |
| Phone photo opportunities | Script, base clip `5220C894` (`clo-photo-op-take-pic`), owned Strafe controller | `213454-750-6b0aad`, held view at 35-39 seconds |

Full filenames start with `capture-20260920-` in staging
`Verification/Chloe Recorder`. Read-only extracted references and disassembly
are in `Verification/Symbol-Inspection-20260920`. The last inspection recording
ends while in Photo Mode; its held position is usable, but interaction exit
timing comes from the earlier complete recording.

Do not broaden detection to every Script state, interior camera, crouching
animation or lever-like resource name. Coin pickup and normal movement reuse
some of those states. Unobserved interactions retain their native cameras.

## Framing and transitions

`src/interaction_camera.hpp` is the authoritative framing/calibration module.
Eye and target points are in metres, in Chloe's upright root coordinate system:
Y up, +Z forward. The target is the reference camera's forward ray intersecting
local Z=0. Engine addresses
and pointer ownership stay in `native_interaction_camera.hpp`; these camera
profiles do not modify her skeleton, poses, facial expressions or source assets.
They can be reused with a mapped actor root but do not establish DAZ compatibility.

The phone profile calibrates the entry eye to root-local
`(-0.3587935, 0.9617292, -1.2115831)` metres using the shared-focus adapter.
This is calibrated from the September 21 before/held pair described below. Its native
viewing direction is retained so the photographed scenery remains in view; it
does not force the Photo Mode reference's exact rotation. Entry waits until
normalized clip phase .12 (the approach turn has settled); release starts at .86
before the phone-lowering animation completes. Its independent setting is
`[InteractionCamera] PhoneRearView=0` by default.

Ordinary entry uses a 0.25-second eased blend. Exit/toggle-off uses 0.40 seconds.
The outdoor lever has an additional quintic ease based on its native animation
phase: full custom framing through .78, exact native framing by .90. The complete
recording starts the next authored shot at approximately .903. This releases
the view over roughly half a second **before** that shot, without delaying its
animation or imposing a fixed frame count. Native pause/time-scale controls
also govern this phase. Clip `187AE500` takes priority over a lingering lever
clip in either order of the animation blend list.

Automatic indoor composition uses the native target's horizontal side and
keeps that decision for the interaction. It does not attempt semantic object
recognition. Manual side changes apply on the next entry.

## Native integration and maintenance

* Map writing uses `CompactOrbit` in `compact_interaction_camera.hpp`.
  The native body focus stays unchanged. Both eye and target curves receive
  the same uniform scale, rotation and bounded offset around that focus, so a
  close view uses a shorter orbit rather than pushing the collision pivot into
  a nearby wall. The unhooked native getters supply one entry reference at
  current arc `+500`, scale `+51C` and canonical pan `+330`. Every hypothetical
  collision/inverse-arc candidate receives that same transform; no output is
  accumulated from the previous frame. Native pan and collision remain active.
  A brief clip gap eases out without recapturing a different pan reference.
* Phone photos retain their accepted shared-focus translation at `77FBF0`,
  including null-direction collision queries. Map writing does not use it:
  inverse helper `77FED0` also reads raw focus directly through `77FD00`.
* Indoor lever target/eye adjustments retain their existing callbacks and
  entry-arc normalization. The outdoor authored handoff is unchanged.
* Symbol inspections use the unmodified native Zoom path.

* The optional Animated hook at `1C141C0` adjusts a private 32-byte input-pose
  copy, then calls the original with all six arguments. The native controller
  still applies its input, constraints and final camera publication. Hook failure
  does not uninstall or disable the seven accepted action-camera hooks.
* Four bounded slots per adapter, owned by the Runtime instance, separate
  simultaneous camera contributors. Each adapter has a short mutex around
  observation/calibration/blending. Worker migration must not reset the view:
  never put these transitions in thread-local storage. Native outer callbacks
  run without the mutex; reference curves are unhooked and do not re-enter it.
  Keys combine controller type, generation, settings, stable owner handle and
  owner generation. A controller address is not its identity: the managed heap
  can relocate a live controller without changing any of those fields.
  They retain identities and transient blend values, never an engine pointer
  for a later dereference. Native owners are resolved and checked on each read.
  Photo Mode, stale generation, invalid transforms or corrupt lists leave the
  native output intact. Root/animation reads are bounded and allocate no memory.
* No per-frame file writes, logs, asset loads, signature scans or `VirtualQuery`
  calls were added. Focus, compact-orbit and indoor-lever readers cache
  observations for four milliseconds per contributor. Compact eye/target
  reference evaluation runs only on entry, not for every collision candidate.
* Recorder timing protocol v4 adds `camera_interaction_pose` for the inclusive
  Animated callback. Native inspection remains observable; phone work is in
  `camera_focus`; map and indoor lever work are in `camera_target`/`camera_eye`. These timings must not be
  summed as exclusive CPU cost. The recorder supports v1-v4; normal Start needs
  no extra switches and the probes stay dormant outside a requested recording.
  Event kind 5 (`camera_query`) additionally saves the controller address,
  settings SID, QPC interval and worker thread for fast focus/final-Zoom queries.
  This is additive to v4; old captures have no such events. The report's input/
  physics inspector includes the nearby camera queries.

## Historical repairs and verification

Earlier entries describe the code at that time. The current crouch retirement
above supersedes all earlier tunnel-framing and tunnel-selection behavior.

### Earlier map jumping and pickup shaking repair

The first interaction candidate (`B32BB7...`) was reported to jump during map
writing and shake while panning near a wall during grenade/treasure pickups.
Its separate map/tunnel eye/target replacement violated the relative curves
used by native camera constraints. A shared-focus adapter initially replaced
that path; the September 21 compact-orbit correction below supersedes it for
map/tunnel. Do not reintroduce independent eye/target replacements.

Pickup recording `capture-20260920-210656-823-d8b873.json` contains 1,161 valid
camera samples. At 2.98-3.76 and 12.06-12.84 seconds, gesture `48A4ECD6`
(`pickup-crouch-high-180-l--part`) runs while the player remains in Move and
the tunnel preset `91FA4BFD` contributes. Even the base animation changes to
ordinary crouch locomotion. Thus neither the preset nor base clip alone can
identify a tunnel. The reader permits only the recorded ambient flashlight
gestures alongside tunnel locomotion; pickups and unknown gestures release it.
Standing/unrelated base clips also veto a lingering crouch blend.

`tests/pickup_state_fixture.hpp` contains all distinct state changes from this
recording and its SHA256 provenance. Regenerate with `export_pickup_fixture.py`.
Tests replay them through the guarded reader and native adapter, requiring
zero camera activations for the complete pickup recording. Native eye/target
machine code, Bezier kernels and recorded map/tunnel curve controls additionally
verify preserved viewing/collision rays across 17 candidate arcs, pan angles,
entry, clip gaps, exit and 30/60/120/144 FPS. Only the unrelated context query is
stubbed in that fixture; this does not simulate the game's world collision mesh.

Run `tests/run_interaction_camera_tests.ps1`, `tests/run_action_camera_tests.ps1`
and `tests/run_performance_capture_tests.ps1` with the configured compiler. The
interaction suite checks native instruction fixtures, actual MinHook trampoline
execution and six-argument ABI, both clip orders, concurrent contributors,
generation/layout failures, Photo Mode, independent selectors, native restoration,
input preservation and transitions at 30/60/120/144 FPS. Python recorder tests
cover v4 ring offsets and continued v3 support.

These checks are not visual/collision acceptance in the game. This remains a
candidate until the supplied interactions are checked in gameplay. Personal and
public source/builds are updated together; the approved `1.0.6` release archive
is preserved until the new candidate is accepted. Exact hashes and installation
status for the latest candidate belong in staging
`Verification/Inspection-Map-Framing-20260921`.

### Null-direction collision focus (follow-up repair)

The C1FA8E candidate still jumps during map writing in
`capture-20260920-214209-385-3f4813.json`: adjacent samples exceed three metres at
9.30, 9.50 and 9.86 seconds while the same Strafe controller contributes. The
native inverse/collision helper calls vtable `+2F8` at RVA `781AFB` with R9=NULL;
the displayed camera normally supplies a direction. Previously adjust_focus
skipped the null call entirely, so native constraints and rendering received
different focus positions.

Keep the original focus call's NULL argument intact. After it returns, the
wrapper uses this live controller's pan vector at `+330` for the custom shared
translation and optional entry reference-eye evaluation. The guarded runtime
also supports a direct null call. Repeated null and non-null calls must return
the same custom displacement without recalibration. The interaction suite now
checks that contract alongside the native curve/ABI fixtures at 30/60/120/144
FPS (310,941 checks). This establishes the corrected contract, not visual proof
that every world-collision jump is resolved.

`CAMERA-REGRESSION-CHECKS.md` describes the simulated query-order/pan sweeps and
negative controls that prove these tests reject the previous bugs.

### Worker migration repair, September 21

The C21542 candidate still fails in map capture
`capture-20260921-052904-622-6be67f.json` and inspection capture
`capture-20260921-052535-514-4f3ffc.json`. Map samples repeatedly jump over one
metre with the same controller and map gesture; inspection does not match the
requested composition. The earlier null-direction correction was insufficient.

Read-only inspection of the loaded C21542 TLS blocks found the same controller/
generation in 14 game workers (evidence: staging
`Verification/Camera-Repair-20260921/legacy-worker-focus-states.json`). Each worker
previously owned independent calibration and fade progress, with a .30-second
stale timeout. Scheduling a camera on a new/infrequent worker therefore restarted
its view or captured a different offset. This affects shared focus, indoor curve
adjustments and final inspection/lever poses, not only the map selector.

State became shared by controller/generation within each Runtime adapter. Tests
move an already-settled camera to a fresh OS thread and back at 30/60/120/144 FPS,
and issue simultaneous candidate queries. All must keep one calibration and one
pose. Separate negative controls restore TLS for all three adapters and must
fail the intended handoff assertions. This repairs a reproduced scheduling
contract; gameplay framing/collision acceptance remains required.

### Compact collision orbit and relocated controllers, September 21

The installed BB9C84 candidate was smoother but still jumped near walls.
`capture-20260921-062444-956-63ca8d.json` records four controller relocations
during map gesture `F252D9F9`, with unchanged generation 24423, settings and
owner handle. Address-keyed caches restarted the blend on relocation. A later
2.62-metre jump occurs without relocation, while panning beside the wall; the
old translated collision focus was a separate source of disagreement.

Map/tunnel now shorten and transform the native orbit around its untouched
body focus. The entry reference is read once; each candidate eye and target
uses one coherent transform. Settings, generation and stable owner identity
retain the blend across controller relocation and worker migration.

Crouch capture `capture-20260921-063041-925-9b5425.json` supplies the held
31.52-37.28-second reference: root-local eye
`(-0.8021634, 0.6406317, -0.7679114)`, target
`(-0.4451931, 0.5653713, 0)`. It also contains repeated gameplay jumps, as does
`capture-20260921-063316-033-ab3a63.json`. The fixture exporter preserves one
native curve set from each crouch capture and the map recording with SHA256
provenance in `tests/compact_interaction_fixture.hpp`. Regenerate using
`python tests/export_compact_fixture.py --help` and its default capture path.
The fixtures omit pointers; tests supply an explicit body focus because the
recordings do not contain that native value.

Inspection capture `capture-20260921-062330-453-c48a9a.json` shows upward
settling with no mouse movement during the interaction, cropping the hips.
The revised profile backs the eye away, raises it slightly, and aims lower to
leave more room below the waist. Native pan still changes the view. The
projection check includes the observed residual upward rotation; visual
acceptance across other inspections remains necessary.

Regression checks execute the native eye/target and Bezier kernels across 17
candidate arcs at 30/60/120/144 FPS, controller relocation, fresh workers,
manual pan, actor translation and toggle-off. They require an untouched body
focus and native object bytes, coherent viewing rays, one entry calibration,
and native restoration. A negative control restores address-dependent keys
and must fail. These are instruction/contract checks, not a world-mesh collision
simulation or a claim that gameplay acceptance has already passed.

### Low crouch and inspection framing, earlier September 21

The user reports that 4A29CF eliminated the collision jumping in the tested
scenes, but rejects its crouch composition as too close/over the shoulder.
Keep `CompactOrbit` and the native collision/identity adapters unchanged.

`capture-20260921-070904-453-5b6ae4.json` supersedes the earlier tunnel reference.
Its held 51.28-55.42s view has eye `(-0.3931439, 0.6799488, -1.5328219)` and
target `(-0.3914942, 0.7295968, 0)` in upright root-local metres. It is farther
behind Chloe and closer to her centre line, with almost level aim. The same
recording reveals two legitimate base locomotion clips missing from detection:
`97A33AFC` (`slope-crouch-30-up`) and `248851F8` (`clo-crouch-idle^walk-45-l`).
They now retain tunnel framing; unrelated/pickup gestures still veto it.

`capture-20260921-071244-148-a3581b.json` supplies the lower inspection view at
9.72-42.04s. Its desired final eye is `(-0.2807286, 0.4596558, -1.1825637)` and
target `(-0.2750137, 1.1478687, 0)`. The adapter's pose is INPUT to native Zoom
constraints: its previous input does not equal the final rendered camera.
Calibrate the eye by adding (desired final eye - measured final eye at 5.70s)
to the previous input. Apply the analogous yaw/pitch difference to the old
input viewing ray. This produces the current source profile. Do not simply
copy the desired final pose into that input or add an assumed settling angle.
This was measured calibration, not an exact simulation of native constraints.
It was rejected in the subsequent inspection recording and is superseded by
the displayed-pipeline correction below. Do not reuse that compensation.

`tests/export_framing_reference.py` regenerates `framing_reference_fixture.hpp`
from these two original captures, including source hashes and the two missing
crouch base/gesture combinations. Tests verify the measured framing correction,
the newly supported states and their continued pickup exclusion. A negative
control removes uphill support and must fail the recorded-state assertion.
The full evidence/calibration is in staging `Verification/Crouch-Framing-20260921`.

Both captures contain camera samples throughout: 3,000 and 2,374 respectively,
with zero rejected camera observations. Normal recorder Start unconditionally
passes `--camera-trace`; the sampler also defaults it on, validates it before
starting, and saves positions, basis vectors, FOV, root-relative position and
native contributors at 50 Hz. Transient invalid reads are counted explicitly
rather than replaced with stale coordinates. There is no manual telemetry step.


### Map smoothing and inspection render path, September 21

These are two separate requests with separate evidence:

- Map: `capture-20260921-074601-928-b1598a.json`, map gesture `F252D9F9`
  at 7.22-13.24s. The user accepts its composition and collision response.
  `CompactOrbit` now blends in over .40s and out over .55s (formerly .25/.40).
  Cubic easing, settled framing, candidate geometry, body focus and pan
  are unchanged. Do not smooth final world positions:
  that would delay collision and player input. Recorded transition steps at
  50 Hz peaked at .234m entering and .195m leaving; these are observations,
  not a promise of post-change gameplay performance.
- Shrine inspection: `capture-20260921-074746-004-ee9009.json`, state
  `A92FAAF1` and Zoom preset `7C507BD0`. The held Photo Mode view at 8-40s
  supplies eye `(-.3290119, .7214622, -1.3101694)` and look-ray intersection
  `(-.5500136, 1.1458958, 0)` in upright root-local metres. The screenshot
  from the user's 7:48 message matches the extracted video frame at 10s.
  This is not the indoor map/toast screenshot. The fixture exporter checks
  the source build, state, Zoom preset and Photo Mode ownership.

The earlier hook at `793000`, return site `799517`, modified a FEEDBACK pose.
The native update first calls `79F260` at `7993AB`, producing the displayed
world pose at stack +240. Later it builds a second pose at stack +170, calls
`793000` at `799512`, and passes this to +410's virtual +10 method. That
method (`CB8290`) stores feedback position/forward for later queries; it does
not produce the displayed +240 pose. Finally `799827` converts +240 to the
local pose saved at controller +870. This explains why arithmetic applied to
the feedback input did not reliably place the visible camera.

The independent optional `79F260` detour now copies its incoming pose, applies
inspection framing to that copy, and passes it to the original six-argument
function. That native function retains its original collision/effect/smoothing
calls (`794440`, `1F85600`, `792990`, `793000`). No feedback-pose overwrite
remains in the shared sway hook. Native pan relative to entry remains, and
other Zoom presets pass through. No controller pointer is retained for later
reads. No native calls occur while the local-state mutex is locked.

Signature/create/enable failure for this optional detour leaves the existing
ledge, lockpick, aiming, map and lever cameras available; the inspection
checkbox then shows unavailable. The hook is in the already pinned module.
Tests invoke the real six-argument adapter, retain a downstream collision
adjustment, and execute the exact supported native prologue through MinHook.
They cover independent failure, input preservation, output identity, native
restoration, relocation and worker handoff. The map motion assertions cover
30/60/120/144 FPS. Negative controls remove
the displayed-path correction or restore abrupt map timing and must fail.
These checks are not a replay of the game's world collision mesh; visual
acceptance still requires gameplay with the installed candidate.

### Phone-photo side correction, September 21 (current)

The user reported that the phone-photo camera cropped Chloe at the left edge,
with the camera too far to her right. Capture `084941-413-60921d` is from the
installed 7C5045 build: all 1,641 camera reads are valid at the requested 50 Hz.
The screenshot `codex-clipboard-16857291-b3fc-4e9d-a0b3-155586337cb1.png`
matches the held Photo Mode composition after repositioning. Evidence remains
under staging `Verification/Phone-Framing-20260921`.

Use `tests/export_phone_framing_fixture.py` to reproduce this calibration.
It validates the original capture SHA256 and build, the phone base animation,
Photo Mode ownership, and unchanged actor root. The normal view at 7.70037s
has local eye (-.929013, .909763, -1.013121); the held reference at 15.50056s
has local eye (-.554294, .965383, -1.224518). The difference is rotated back
through the observed pan from entry at 4.06107s, then converted into the entry
actor basis. Adding that displacement to the old 7C5045 profile yields the
new profile above. Directly substituting the held coordinates would ignore
the native output and the user's intervening pan.

Only the phone profile changes. FocusShift's shared collision/render path,
entry/exit blend, native view direction and manual pan remain intact. The profile supplies a
transient framing offset; recorded absolute world coordinates are never written
to the running game.
The fixture checks the corrected displacement at 30/60/120/144 FPS, and a
negative control restores the old profile and must fail. This is position
calibration, not a replay of final native collision or a pixel-identical view:
the reference also includes a small manual direction change, while the mod
continues to use the native direction. In-game visual acceptance is pending.
