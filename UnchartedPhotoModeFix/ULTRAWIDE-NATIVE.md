# Independent live ultrawide fix

## Supported target and user behavior

This adapter belongs to Photo Studio and uses only the existing MinHook/ReShade
runtime. It does not load or call any third-party ultrawide binary. The exact
supported Lost Legacy executable remains SHA-256
D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A.

The top-level Photo Studio checkbox persists as `[Ultrawide] Enabled=0` in the
existing add-on INI. Default is off. It can be changed during gameplay or a
cutscene; no restart is needed. The two supported output resolutions are exactly
3440 x 1440 and 2560 x 1080, detected from the game's output dimensions. These
are slightly different ratios and are never replaced by a rounded 21:9 value.
Other resolutions retain native behavior even if the preference is saved on.

Enabling the master also enables and saves `[PhotoMode] FitFramesToUltrawide=1`.
On startup, an enabled master always enables frame fitting. The frame checkbox
stays checked and cannot be separately disabled while the master is on. With
the master off, frame fitting is again an independent saved preference; turning
off the master does not discard the frame preference it previously enabled.

## Native ownership and live restoration

`native_ultrawide.hpp` installs three guarded hooks as one adapter:

- `160A940`: native frame dimension/update function, taking previous and next
  frame pointers. The original runs normally. A thread-local marker allows only
  its existing aspect query to receive the desired ratio. After the original,
  the current frame's cinematic insets at `1113C` are zeroed when enabled at a
  supported output size. No frame pointer is retained.
- `17B01C0`: native aspect selection. Its return is overridden only inside the
  owned dimension callback and only for return address `17AD662`. The packed
  width/height argument is used directly. All other callers, recursive queries
  and unsupported dimensions return the original result. No user graphics
  option or config file is rewritten.
- `17391F0`: native main view-frustum builder. Only the frame setup call returning
  to `149116`, or a camera job returning to `1A3E64E` with identity matching a
  current frame's main camera, is eligible. Reflections and other callers stay
  native. The adapter copies the RenderCamera's first `3E4` bytes to aligned
  stack storage, validates perspective optics, and reduces its horizontal
  cotangent by a factor of 1.06. The original builder consumes that copy
  synchronously. Its output has a six-percent horizontal/vertical guard band;
  the actual render camera, projection/FOV, near/far distances and original
  object data are untouched.

All RVAs above are relative to tll.exe. Seven exact byte guards and the host's
full-image identity gate are required. Hooks are created before activation,
rolled back on install failure, and the add-on is pinned while they exist.
The legacy core/UI and Rose ASI are rejected if already loaded. Existing native
adapters and their strict callback ownership rules remain unchanged. The
thread-local dimension marker holds no lock and is not a Photo Mode engine-call
permission scope.

The native engine calculates fresh aspect/viewport/inset values every frame.
Turning the option off simply lets the original values pass through again;
there is no cached camera, one-time patch or stale global state to restore.
Global dimensions: `66E7048` is the actual output, `66E7050` the selected viewport.
Culling camera identity is read from frame pointers `6B18088`/`6B18090`, field
`10910`. RenderCamera optics are `390` (inverse aspect), `394` (horizontal
cotangent), with orthographic flag `3E0`. Frame fitting retains its existing
per-artwork layouts and its native drawing/capture path.

The visibility margin addresses frustum-edge rejection. It does not disable
occlusion, force unloaded scene assets to appear, or change streaming/LOD rules.
Do not describe it as a guarantee that all scene pop-in has been eliminated.

## Verification and maintenance

Run `tests/run_ultrawide_tests.ps1` with LLVM-MinGW. It executes the real MinHook
trampolines on native-shaped fixtures, including exact-return-address calls,
both resolutions, live on/off restoration, repeated native writes, unsupported
sizes, camera identity/secondary-view exclusions and corner geometry. Run the
Photo Mode options/render regression because frame checkbox integration changes.
The normal build includes both. `-CompileOnly` remains available separately.

Compiler/linker maps and read-only runtime observations can inspect the status,
requested flag, output size, corrected frame count and expanded frustum count.
Counters are diagnostic evidence that paths executed, not visual acceptance.
The frustum hook rejects unrelated callers before any process-memory query.
An optional `-Benchmark` on run_ultrawide_tests.ps1 measures the actual detour
paths on a CPU-only fixture. The recorded median unrelated-call cost fell from
350.5 ns to 2.1 ns; eligible main-camera work stayed approximately unchanged.
This is not an FPS benchmark and does not measure additional visible geometry.
The task's private evidence is under Verification/Ultrawide-20260920. Record
personal-game visual acceptance separately from public-package loading checks.

## Replacing and recovering the former local fix

Close the game before changing binaries. The old UI, core, its Zydis dependency,
settings-persistence companion, their INIs and dedicated logs were moved out of
the active game directory to `ChloeAddon-Backups/20260920-replaced-ultrawide`.
The import audit found only the former core imported Zydis. That directory also
contains the previous personal add-on and configuration, with checksums. Source
and a second baseline backup remain in staging. Other mods are unchanged.

To recover the old setup with the game closed, restore that backup's original
files to their prior game-relative paths and restore its older Photo Studio
binary. Do not run both ultrawide solutions together. Public packages contain
none of the former fix's files; existing users of that fix must move them out
before launching the independent option. Preserve unrelated mods and personal
settings/libraries. Keep the exact executable guard and the byte contracts when
porting; never bypass a new game version by replacing only its hash.
