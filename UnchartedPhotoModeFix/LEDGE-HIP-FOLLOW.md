# Ledge hip follow — release 1.0.6, September 20, 2026

Status: the original hip-follow was approved for release 1.0.6. The additional
high-anchor correction below is a built candidate awaiting in-game acceptance.
Compiled/fixture evidence is in staging `Verification/Ledge-Entry-20260920`.
No separate item-by-item visual test checklist was recorded. Prior source seals
and public 1.0.5 artifacts remain recoverable.

## Behavior

The existing low rear ledge/hanging camera now translates its vertical focus
toward Chloe's animated pelvis. Small errors retain the accepted 60% correction.
For an anchor above the desired hip framing, smoothstep increases this to 100%
between 0.25 and 0.85 world units of error. Downward correction is capped at
2.25 units; upward correction retains the 1.25-unit cap. Both eye and target
receive the same focus translation. This acts during the original evaluator,
without a separate delay, counter or accumulated interpolation.
Horizontal framing, orbit direction, manual vertical arc, native collision,
blending and the optional automatic-recentering suppression remain native.
No new setting: disabling the existing ledge camera also disables this follow.
Lockpicking, aiming and other player/controller types pass through unchanged.

Both user-supplied unsupported and braced holds used CameraControlEdge with
SID 507B0BFE, so the policy uses measured focus error rather than guessing foot
support from a controller ID. A published-pelvis sample tracked rendered updates;
no bone-publication delay was established. Evidence and recording (31) samples:
`Verification/Unsupported-Hang-20260920`. The new policy passed 14,018 normal
fixture checks plus four failure fixtures (34/34/35/35). These checks do not prove
that the final camera transition feels faster.

These strength/bound values are a candidate tuning, not a measured optimum.
The mathematical checks do not establish final rendered framing. For future changes, repeat the
user's recording (28), especially its grab/climb at 18.8–20 seconds. Check a static hang, side movement, pull-up, manual pan,
both camera sides and the ledge toggle off/on.

## Native ownership and exact supported build

The SHA256-pinned Lost Legacy tll.exe is unchanged from NATIVE-LOCKPICK-CAMERA.
One additional transactional MinHook (seven total) observes the original
focus evaluator RVA 77FBF0. Windows x64 signature: explicit output pointer
returns in RAX; arguments are camera, output, other controller, direction,
and native anchor output pointer. Always call the original first. Only its
returned focus is adjusted; its separate anchor output remains untouched.
Both Edge and Strafe vtable +2F8 must point at that evaluator.

Native 77FD00 calls +2C0 / 77F8E0; its +2E8 call differs by camera:
Edge uses 720D30 (ledge locator camera+70F0), whereas Strafe uses 772060
(player LookAtPos). This explains why fixed reference offsets can leave the
subject rising away from the camera during a mantle. The supplied video
establishes the symptom; it does not by itself prove timing/latency.

The camera owns a player handle at +108 and generation +110; 7723E0 validates
indirect+8 and player+BC. Require local player index +128=0, Chloe vtable
2A4BFE8 and type +170=3F334972. The player-owned locator set at +1E0 stores
count/total at +4/+0, table at +8 and animation data at +10. That owner must
match player+1A0 -> +20. Find `targPelvis` by native SID 1EC37151 in each
48-byte record (+20 SID, +24 signed joint index), rather than assuming a
locator array index. The current observed locator index was 13, bone 3;
these observed indices are not hardcoded. Require zero local XYZ offset.

Animation data+30 is the joint cache. Require the known Chloe hierarchy
4B0F5DE3 / 651 nodes, matching data+20 and cache+C8. Native accessor 1687C90
reads the published world joint at cache+D8 + joint*32, and would solve an
unpublished joint if cache+E0 exists and bit (joint%64) in cache+40+8*(joint/64)
is clear. The adapter deliberately skips that case. It only copies an already
published position, never calls a native animation function, waits for jobs,
retains an actor pointer, allocates memory or calls VirtualQuery per evaluation.
Native 18B7060 proves the locator stride/bone link and the same cache mapping.
Exact code bytes for these assumptions are guarded during installation.

The pure policy in native_ledge_follow.hpp rejects nonfinite/out-of-range or
implausibly distant positions. Unknown layouts, pending bones and missing
owners leave the original focus intact. No per-frame integrator: repeated
inverse-arc candidate evaluations cannot accumulate correction or depend on FPS.

## Maintenance and recovery

### Downward anchor settling

The user accepted the character-shadow improvement but reported that the
adaptive focus correction still waited too long around Chloe's hands. Edge
update 71FB10 separately damps the +70F0 anchor using the native vector spring
1D5560, velocity at +7030, at the exact call returning to 7204FB. This happens
before the existing focus/eye/target curves. The new adapter accelerates only
the vertical component when that anchor is moving down: gain ramps from 1 to 3
over a 0.05 to 0.35 metre drop, rejecting nonfinite/unreasonable inputs.

The guarded spring kernel writes only its velocity and output. It is evaluated
on copied inputs at the faster rate, then normally on the original inputs; only
the copied Y output/velocity replace the normal Y values. X/Z/W remain exactly
native. Native frame delta is unchanged; no per-evaluation integration or final
camera overwrite is added. The exact caller, Edge vtable, local-player index,
existing ledge toggle and unrestricted authored profile are all required.
Other shared spring users, upward motion, manual arcs and collision retain their
original behavior. There is one additional scratch kernel call per qualifying
Edge update, with no allocation or Windows memory query in this hot path.

The camera fixture executes the actual hash-checked native spring bytes at
30/60/120/144 FPS, verifies faster downward settling without overshoot, exact
horizontal/weight/velocity parity, and unchanged disabled, upward, other-camera,
zero-delta and unrelated-caller paths. Live hanging timing still needs acceptance.

### Camera installation regression and prevention

The 5AA8 personal / 3CFC public candidate attempted to hook the shared spring
entry at 1D5560. Its prologue contains AVX instructions that bundled MinHook
1.3.4 cannot decode. Making it an eighth required hook rolled back all seven
established hooks, disabling ledge, lockpicking and aiming together. The earlier
mock installation tests did not detect this; the live read-only failure record
is in Verification/Hidden-Cutscene-Pause-20260920/live-camera-failure.json.

The correction leaves that kernel unmodified. A separate optional hook replaces
only the native five-byte CALL at 7204F6. native_ledge_damp_hook.S recreates the
native return address (7204FB), then tail-jumps to the adapter with unchanged
x64 argument registers, stack arguments and alignment. Never call the MinHook
call-site trampoline as if it were the kernel: original_damp_ points directly
to the guarded, unmodified kernel. The shim is linked by build.ps1.

The original seven camera hooks install first. Optional signature, creation
or activation failures leave those seven active; separate readiness/error
fields report only the unavailable settling enhancement. Pinned module and
trampoline lifetime rules remain in force for callbacks already in flight.

run_action_camera_tests.ps1 now also invokes run_ledge_damp_hook_tests.ps1.
This second fixture links actual MinHook and the production assembly, reproduces
the unsupported old kernel entry, installs all real camera hooks in a relocated
copy of the exact game image, and executes the patched native CALL. It verifies
stack/return behavior, native restoration, enabled/disabled Y behavior and exact
other-channel parity at 30, 60, 120 and 144 FPS (1,084 assertions). The main
fixture passes 15,277 assertions; separate optional-failure cases prove the
existing cameras remain usable. No game process is opened by these fixtures.

After installation, read_runtime.py in Verification/Camera-Install-Repair-20260920
checks all seven base detours and the separate call hook in the actual running
game. This live installation check is required before reporting the cameras
restored. In-game framing feel and hidden-pause audio still require acceptance.

Run tests/run_action_camera_tests.ps1 against the exact supported executable.
It exercises the real adapter with native-shaped buffers plus original image
signatures, including transactional hook failure, every manual arc, repeated
focus evaluations, invalid ownership/rig/locator data, pending bone fallback,
known hanging vs other controllers and zero hot-path memory-map queries.
Run tests/run_photo_options_tests.ps1 for the independent recentering gate.
Build with build.ps1 -CompileOnly after those checks.

Pre-change files: staging Backups/2026-09-20-Ledge-Follow-PreChange.
Full accepted baseline: Backups/2026-09-20-8D9A-Personal-Source.
Do not edit source seals. Install only after the loaded game has closed, back
up the existing add-on and preserve INIs/libraries/mods. Public candidate
shares both native camera headers/tests; retain its existing release labels.

## Jump/drop and roll-over entry direction

Recordings `capture-20260920-212010-043-5605e4` and
`capture-20260920-212241-359-202edf` show Edge starting before Chloe finishes
turning to face the wall. Native pan `+330` can remain on her front side while
the root turns almost 180 degrees; collisions then squeeze the camera against
the wall and aim it upward. Faster vertical settling alone cannot fix this.

`ledge_entry_camera.hpp` corrects only a verified, newly activated Edge camera
that still faces her front hemisphere after the root direction stabilizes.
It waits for the exact Edge player state and 60 ms of stable root yaw (within
0.02 rad), then eases a shortest-arc yaw offset over 0.45 seconds. The initial
calibration window is bounded to 1.2 seconds; timestep advancement is capped
at 50 ms so a pause/stall cannot cause a jump. Rear/side entries remain native.

Four shared Runtime slots are keyed by the real controller address and generation.
Only native activation arms a slot; candidate/controller copies evaluated by
collision code cannot arm it. Getters rotate a local direction copy. They never
write native pan, actor transforms or a published camera. After settling,
manual pan retains its full range and never rearms the correction. Root/QPC
reads stop when the bounded transition completes. Collision checks remain native.

`export_ledge_entry_fixture.py` derives 11 entry traces from those recordings;
the generated header records their hashes. `run_action_camera_tests.ps1` replays
each trace at 30/60/120/144 FPS through the real adapter with 17 candidate arcs,
manual pan, copied controllers, invalid owners and optional-install failures.
Normal adapter checks: 448,691; the existing actual-MinHook/assembly fixture:
1,084. These tests do not reproduce the game's collision mesh or replace visual
acceptance of the jump/roll entries.
## Worker ownership, September 21

The entry transition belongs to the native controller/generation, not the game
worker. Activation, focus updates and eye/target queries share four Runtime
slots behind a short mutex. No engine outer callback executes under that lock.
The former TLS cache lost the seed when the engine scheduled the camera on a
different worker. A fresh-thread replay of every recorded entry reproduced the
loss; shared state preserves the settled correction and subsequent manual pan.
The negative regression runner independently restores TLS and must reject it.
