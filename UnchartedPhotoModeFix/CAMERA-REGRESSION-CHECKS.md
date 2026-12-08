# Offline camera regression checks

The test harness executes selected instructions from the exact supported game
image with native-shaped objects and the production camera adapters. It does
not launch or control the game. It is not a simulation of the complete engine
or its collision mesh; passing it does not prove an unseen level is correct.

Run from the project, with LLVM-MinGW on PATH (or pass `-Compiler`):

1. `tests/run_action_camera_tests.ps1`
2. `tests/run_interaction_camera_tests.ps1`
3. `python tests/run_camera_regression_proofs.py --compiler <compiler-path>`

The first two include actual MinHook/assembly trampoline execution and optional
hook-failure isolation. The third makes private copies under build, deliberately
reintroduces ten known bugs, and requires each copy to fail at its designated
assertion. Compilation errors, crashes and unexpected failures do not pass.
It cleans these copies and saves `build/camera-regression-proofs.json`.
Production source and installed DLLs are never modified by the proof runner.

## Coverage from the September 20-21 recordings

- Phone collision/render disagreement: 32 direction-less focus calls must use the
  same translation as rendering. Further time-controlled sweeps at 30, 60, 120
  and 144 FPS alternate render-first and collision-first order, including the
  first entry query. They move the actor root, pan the camera, reverse the order
  of 17 candidate arcs and disable the toggle during motion. Native eye kernels
  must produce matching candidate positions; no query may mutate native camera
  bytes, accumulate offsets, restart calibration or make a discontinuous step.
- Native crouching and pickups: the custom crouch option is retired. Recorded
  uphill and left-turn base/gesture blends run through the guarded reader and
  native eye/target kernels at 30/60/120/144 FPS, with 17 candidate arcs, manual
  pan and all remaining interaction options enabled. Eye, target, body focus
  and controller bytes must stay identical to the native output. No calibration
  callback may run. Recorded grenade/treasure states must also stay native.
- Jump/roll entry: 11 real entry traces are replayed at all four frame rates,
  including the actor's turn after Edge starts and an already-correct rear
  entry. Tests cover bounded settling, manual pan, candidate controller copies,
  native state preservation and absence of memory-map queries in hot callbacks.
- Existing cases retain independent option checks, Photo Mode ownership,
  stale generations, malformed animation lists, concurrent contributors,
  layout mismatch, native restoration and authored lever-shot handoff.
- Worker migration: a settled phone, indoor lever, authored lever
  camera keeps its calibration/pose when a fresh OS thread evaluates it. Phone
  handoffs run at 30, 60, 120 and 144 FPS, plus concurrent candidate queries.
  This covers the scheduling contract missing from the earlier single-thread
  simulations. The same camera/generation was observed in 14 live workers.
  Each of the 11 recorded ledge entries also transfers to a fresh worker after
  settling: the activated correction must survive and must not rearm.
- Compact map orbit: three native curve sets from `63ca8d`, `9b5425`
  and `ab3a63` stress the remaining map adapter with varied geometry through
  native eye/target and Bezier instructions. The tests
  check 17 candidate arcs at all four frame rates, reversed query order, manual
  pan, translated actor/focus, six relocated controller copies and fresh worker
  threads. Body focus and native object bytes remain unchanged; both viewing
  ray endpoints share a uniform transform; calibration occurs once; toggling
  off restores the exact native outputs. Recorded pickup states must not
  activate this adapter. Regenerate `compact_interaction_fixture.hpp` with
  `tests/export_compact_fixture.py`; each case records its capture SHA256.
- Native symbol inspections: the custom feature is retired. Real MinHook must
  leave the original Zoom entry bytes unchanged. The Inspect state must not
  select any camera profile, regardless of enabled remaining options. At
  30/60/120/144 FPS, all shared callbacks retain the original focus, eye, target,
  displayed pose and controller bytes through manual pan. No calibration runs.
- Phone framing: `phone_framing_fixture.hpp` preserves the 60921d before/held
  positions and entry/observed pan, with capture/build identity. The recorded
  displacement is checked through FocusShift at all four frame rates, including
  exact release to native behavior. Its exporter explains the coordinate
  conversion. Native world collision and final view direction are not simulated.
- Map smoothing: at 30/60/120/144 FPS, entry/exit peak blend speeds must remain
  below 4.0/2.9 per second, with unchanged settled composition and exact native
  restoration.

The ten negative controls remove null-direction handling, neutralize ledge
entry correction, independently restore worker-local focus, curve, final-pose
or ledge-entry state, restore address-dependent contributor keys, re-enable
the retired inspection state selector, restore overly fast map timing, or
restore the phone profile that cropped Chloe at the edge.
Each must fail at its intended assertion. The two obsolete custom-crouch
mutations were retired with that feature. These checks are stronger than
checking only that new code passes, but cannot catch every future regression.

For each new gameplay bug, preserve its recording, identify the violated engine
contract, add the smallest representative fixture with SHA-256 provenance, and
prove that the test rejects the old behaviour. Do not replace real recordings
with invented states when the user has supplied evidence. Keep newly observed
engine states narrow; unknown interactions retain native behaviour.

Still requires gameplay acceptance: collision against actual walls/geometry,
framing comfort, animation/camera ownership outside the recorded cases and
live performance. Native cloth telemetry records CPU controls rather than the
completed GPU hair shape. The vehicle-map hair glitch has no established cause
yet; an input/cloth-enabled recording is needed to narrow it down.
