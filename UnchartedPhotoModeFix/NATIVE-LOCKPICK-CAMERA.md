# September 20 candidate: animated hip follow

See [Ledge hip follow](LEDGE-HIP-FOLLOW.md) for the new seventh hook, published
joint ownership and candidate validation. Existing reference constants below
are retained; the shared vertical focus now moves toward the animated hips.

# Action cameras: measured framing with native panning

Current implementation: 6606, September 10, 2026. Accepted ledge geometry remains
4D2A; D5AC removed costly callback memory queries. 6606 adds vertical sensitivity
and a native Zoom settings adapter. EF86 reached ordinary ledges,
but the user rejected its composition and restricted pan. Do not treat EF86's
unrestricted yaw setting or its offline fixture as gameplay acceptance.

## Behaviour

Photo Studio > Camera retains independent Lockpicking camera and Ledge-hanging
camera checkboxes, each with Reverse camera side. Choices persist in the same
INI sections and keys. Re-enter an interaction after changing its setting.
Original disables that activity's changes. A separate Aiming camera checkbox
selects the reference view for normal no-cover pistol/rifle aim. Photo Mode
retains its native behaviour.

The current ledge shot uses the user's latest, more centred reference. It was
captured read-only in frozen Photo Mode, including the final projection, the
native Edge curves and the player's root transform. The user's selected reverse
side is the measured side; the other choice mirrors it.

| Native-focus quantity | Measured value |
| --- | ---: |
| Horizontal camera radius | 1.91240 m |
| Camera Y | -2.79201 m |
| Target Y | -1.85735 m |
| Target shoulder offset | 0.36318 m |
| Offset from native rear direction | 11.81967 degrees |
| Resulting upward view | 26.82346 degrees |

The reference was at (-384.241882, -4.341537, -52.839809) with horizontal FOV
90.435684 at 3440x1440. Those world coordinates are evidence ONLY: they are never
written into a gameplay camera. Native 73.73-degree base FOV with the installed
ultrawide correction already gives that lens; no new FOV override is required.
The two middle curve points encode the measured eye/target height and distance.

## Pan ownership and the EF86 defect

EF86 squeezed the ledge arc from its native -3.15..+2.15 m vertical extent to
-1.55..-0.15 m. Its middle eye height was -1.25 m, about 1.54 m higher than the
user's desired -2.792 m. It also inherited an arc position around 0.40 from the
preceding controller, rather than starting at the calibrated middle (0.50).

The old yaw clamp hook and per-object seed/LRU bookkeeping are removed. Native
camera copies were being tracked as new owners, and a temporary yaw constraint
only changed the native smoothed target. An unrestricted settings range did not
prove an unrestricted or stable rendered view.

The replacement rotates copies of the direction passed into the native eye and
target curve evaluators. The native input accumulator, auto-alignment state,
limits and caller's direction remain untouched. Full native horizontal travel
is retained, and ordinary auto-alignment returns to the chosen offset. The ledge
target has a small shoulder offset, matching the reference's framing.

Only native activation sets current/desired vertical arc values to 0.50. Native
updates, settings reloads and copied controllers preserve their current pan.
The ledge arc now reaches at least -3.60..+2.15 m; lockpick reaches at least
-2.20..+2.15 m. Wider authored endpoints remain intact. The upper end retains
native target height so the camera can look down onto the surface above a ledge.
Lockpick retains its previously selected low middle shot and 45-degree offset.
Collision, camera blends, aiming and final publication still belong to the game.

## Native ABI and guards

Supported tll.exe SHA256:
D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A

Five pinned MinHook detours are installed transactionally with a closed ready
gate until all five are enabled. Failure disables all hooks and keeps pinned
trampolines valid for callbacks already in flight.

| RVA | Contract |
| --- | --- |
| 784EC0 | Settings reader: camera, destination, settings SID, spawner SID. Returns original spawner pointer. |
| 773680 | Strafe activation: camera, explicit output, instance. Returns original output. Edge activation calls it. |
| 77C850 | Target evaluator: camera, explicit output, focus vector, direction vector, float arc, up-vector pointer. |
| 77C920 | Eye evaluator: camera, explicit output, focus vector, direction vector, float arc, float scale. |
| 7955E0 | Shared Zoom settings copy: destination, source; preserve original integer RAX return. Only two verified caller sites allow editing. |

The last two callbacks have DIFFERENT sixth stack arguments. They return explicit
output pointers, not C++ vector aggregates. Vtable slots 300/308, exact prologues,
settings destination and native vertical-coordinate stores are checked against
the original executable. Do not swap eye and target: 77C850 uses curve+90;
77C920 uses curve+10. Neither callback patches the final renderer camera.

CameraControlEdge vtable: 2985388, update 71FB10. CameraControlStrafe: 298E820,
update 7783B0. Only Edge and recognized Strafe lockpick/hang SIDs are selected.
Settings prefix is camera+5C0, size 11C. Current/desired arc coordinates are
camera+500/+50C. Native yaw remains -180..180 at settings+10C/+110; explicit
narrower or world-space constraints cause the mod to leave that camera alone.
Nonfinite curve/direction inputs fail before writes.

No per-camera registry, heap allocation, mutex, polling job or per-frame file
write is added. Disabled settings bypass camera page checks. Diagnostics use
bounded scalar counters; the private log records activation changes only.
The evaluation count includes native helper evaluations, not rendered frames.

## Vertical sensitivity (6606)

`[LedgeCamera] VerticalSensitivityPercent` defaults to 40 and clamps to 10..100.
The reader changes only settings+118 in addition to the existing 4D2A geometry.
Native copy instruction 77F2F0 moves record+118 to the destination+118; the
destination is camera+5C0, so the runtime value is camera+6D8. At 77C4CC, the
native integrator multiplies this value by vertical input, followed by its
existing device, time and damping factors. Both instructions are byte-guarded.
The captured native value was 4.5, becoming 1.8 at 40%. Every settings reload
starts with the fresh native value, preventing cumulative sensitivity decay.
No horizontal-input, endpoint, initial-arc or recentering factor changes.

## Reference aiming view (6606)

`[AimingCamera] ReferenceView` defaults to 1. `aim_camera_profile.hpp` owns the
six normal no-cover pistol/rifle SIDs, resolved from the shipped SID database.
The t1 rifle record was identified live; not all weapon overrides are stored
in the ordinary camera archive. Do not generalize the edit to all Zoom presets.

The shared copier also serves non-camera buffers. Derive a controller from
destination-8A0 only for the verified return addresses 795512 and 79C1A6. Their
call sites are checked at 795500 and 79C194 before installation. Require the
exact Zoom vtable 2992170, player index zero at +128, and an allowed SID at +894.
The original copier executes first, and only its fresh destination's first
three finite floats change. Cached baseline copies at other callers remain
original. No memory-map query, registry or allocation is added to this path.

`__builtin_return_address(0)` must stay in the noinline callback: it identifies
the native caller through the MinHook jump. `_ReturnAddress` is not an available
linkable intrinsic in the supported LLVM-MinGW build. Preserve the original RAX
value as uintptr_t; do not infer a vector or aggregate return ABI.

Native +8A0/+8A4/+8A8 encode positive left/back/up in the aiming basis. 79DFE0
constructs the primary eye position using that basis; 79E320 adds the anchor.
The calibrated additive delta is (+0.07681047, +1.18834326, -0.30209667) metres.
Shoulder mirroring remains native. Target anchor +8B8, secondary offset +8AC,
collision offset +8D0, lens, spread and recoil fields are unchanged. Native
Zoom update 797C40 and publisher 796A20 continue to evaluate and publish the
camera. This deliberately avoids a separate final-render camera that aiming
could fail to follow. The user accepted centered bullet alignment in 6606;
future camera changes still require a live firing check.

Evidence is in `../Verification/aim-camera-20260910`. `reference-live.json`
hashes the bounded 32 MB `reference-arena.bin`; `reference-controllers.json`
identifies the sole captured Zoom object. The calibration script transforms
the native eye at +870 through the player root, subtracts it from the frozen
reference eye, then projects the delta onto the native aim direction at +7F0.
The reference FOV was 68.796921 degrees; native 54-degree FOV with the existing
ultrawide correction already supplies it. World positions and captured process
addresses are evidence only. Reproduce without accessing the game:

```powershell
python ..\PlaybackResearch\calibrate_aim_reference.py
```

The recorder's first 88 bytes of `action_camera::Runtime` retain their previous
layout. Zoom copier/choice and sensitivity fields are appended, not inserted.
New recorder profiles must reference the exact release hash and sealed map.

## Reproduction, acceptance and recovery

`../Verification/camera-pan-ledge-20260910/user-exact-reference-live.json`
contains the exact loaded EF86 code verification and reference camera snapshot.
`user-reference-focus-live.json` supplies frozen native focus/root data.
`../PlaybackResearch/calibrate_ledge_reference.py` derives the relative values.
The original reference PNG is preserved beside the evidence.

`tests/run_action_camera_tests.ps1` loads signatures and vtable entries from the
hash-checked original executable. The real adapter is exercised with explicit
native-shaped ABI fixtures, the measured projection, full-circle input, upper
travel, settings reloads, copied controllers, disabled/unrelated/restricted
cameras, malformed data and partial installation failures. These establish
contracts and geometry; they do not establish native collision or gameplay.

In-game checks: grab a ledge; compare the initial framing with the latest user
reference; pan both ways and upward; shimmy/corner/aim/climb/drop/regrab. Repeat
lockpick/cancel/retry/finish near a truck or wall. Check the independent options,
restart persistence and Photo Mode free camera. Record user acceptance separately.
The release document records the installed seal and full recovery receipt.
