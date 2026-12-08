# Chloe secondary motion

In Photo Studio, open **Character** and enable **Breast and glute physics**. The add-on saves the setting under `[Character]` as `UHSBodyPhysics`. It defaults to off and operates independently of the character appearance. Implementation and fixture checks are complete in the development build. Live gameplay verification is pending.

**Physics intensity** scales the final displacement of both breasts and both glutes from 0% to 200% in 1% steps. The default is 100%. The slider previews while dragging and writes `[Character] PhysicsIntensityPercent` on release. The underlying spring keeps running at zero so moving the slider back up during play uses the current motion. Gameplay validates the player, skeleton, hierarchy and generation directly. It can continue sampling while the separate cinematic handle is being rebuilt.

The solver in `UnchartedPhotoModeFix/src/uhs_body_motion.hpp` ports the UHS locomotion defaults. The existing hierarchy observer feeds four fresh skinned-joint positions to `character_motion.hpp` in world-space metres, Y up. It converts the resulting displacements back into model space before the game consumes the pose. The selected joints are the two breasts and the left and right upper-leg rear helpers. The stock shirt and trousers contain weights for those joints. All four are named joint indices in the first solved segment of the supported Chloe skeleton.

Firing while standing can also drive both glutes. The adapter samples the right-hand prop attachment relative to the upper chest once per presented frame. The UI thread samples the game’s aiming state even with HUD fading disabled. Only an aimed grip contraction starts a pulse. Lowering the weapon allows an existing pulse to finish. During locomotion both rear springs follow the hip center with a smaller contribution from each thigh. Their output uses 38% gait gain and a 68 ms smoothing time. The physics toggle and intensity slider apply to this motion on either appearance. The input follows Chloe's pose, so weapon sounds alone do not trigger it. The stationary firing fixture compares two timed recoil kicks at 30, 60 and 120 frames per second with an identical pose holding steady. It also checks settling, the zero intensity setting and duplicate pose evaluations. The full add-on build runs this test.

The recoil pulse brings the two sides inward, relaxes them outward and carries a smaller vertical bounce. A separate directional wave peaks at the upper glute and then at the lower glute. Both settle within 0.42 seconds. The pair compression is capped against hip width. The direction comes from the weapon hand's inward movement relative to the chest when the pulse begins. The solver records that direction across the hips and toward the back, then applies it in Chloe's current hip frame. A side-facing shot produces an oblique kick. The upper-to-lower sequence follows her spine as she leans. Overlapping shots keep independent directions. The adapter combines translation and a small rotation about each rear helper's weighted center. Source-only builds include a damped fallback. To build the private animation profile, run the following from `UnchartedPhotoModeFix` using your own DAZ library paths.

```powershell
./build.ps1 -CompileOnly -RecoilPack 'D:/Inputs/ACBounce-MegaGluteAnimations-G9' -GenesisDefinition 'D:/DAZ Library/data/Daz 3D/Genesis 9/Base/Genesis9.dsf'
```

The generator samples clip 17 for the initial vertical response and clip 26's descending return for the upper-to-lower ripple. It measures displacement from the supplied figure and morphs into a 100 Hz profile under `build/`. The public source contains the generator. The full build runs the recoil tests with the selected profile. A compile-only build skips tests. The motion fixture checks forward and oblique shots, mirrored aim, and a rolled hip frame by measuring two skinned points.

The solver starts fresh after a change of player or animation owner, a long frame gap, teleport, or toggle. A repeated evaluation in a presented frame reuses its displacements. Strictly frozen Photo Mode uses the solved pose directly. The hierarchy adapter verifies ownership, segment size and the output allocation before applying the translations. Disabling the setting allows the next native evaluation to publish its normal pose.

## Reproduce the offline tests

From `UnchartedPhotoModeFix` with LLVM-MinGW on PATH:

```powershell
& x86_64-w64-mingw32-clang++ -O2 -std=c++20 -static tests/character_motion_tests.cpp -o build/character_motion_tests.exe
& ./build/character_motion_tests.exe
& x86_64-w64-mingw32-clang++ -O2 -std=c++20 -static tests/uhs_body_motion_tests.cpp -o build/uhs_body_motion_tests.exe
& ./build/uhs_body_motion_tests.exe 'D:\Codex Temporary\Chloe source inspection\physics-test\samples.txt'
```

To regenerate samples, put `tests/sample_uhs.gd` and the original UHS `scripts/secondary_motion_solver.gd` in a scratch Godot project. Run Godot headless with `--path <project> --script res://sample_uhs.gd`. The reference covers 360 timed samples, disabling, re-enabling, and a teleport. The game-side math test covers a rotated root, duplicate evaluations and a new player generation. Gameplay checks should cover walking, sprinting, stopping, entering and leaving Photo Mode, and switching the setting on both appearances.
