# Sunlight and character shadow quality

## U4 repair candidate, 26 September 2026

This section supersedes the LL-only scope below for U4 SHA256
023eaf8fa969148266149a48bada2b3830c43c267f1850c4d397ded1b1885c80.
It does not claim live visual acceptance of U4 shadows.

U4's size/ambient hooks use RVAs 1579118, 15791D4 and 13FFDD. Its budget
hook at 157967F now uses native_uncharted4_shadow_budget_hook. The original
shared budget hook remains unchanged for Lost Legacy.

At 157963E U4 loads R8D from global 34B5D5C, the current frame-pool chunk
size. It saves this at [RBP-58] and compares the requested shadow bytes against
R8D at 157968B, before checking the selected 160/320 MiB shadow budget. Later
downsize passes use the saved value. The earlier live read observed a 24 MiB
chunk. Raising only RCX to 512 MiB cannot remove this earlier size restriction.

When either shadow improvement is on, the U4 detour raises only the local R8D
limit and its spill to the known tier budget if the existing chunk is at least
24 MiB and smaller than that budget. Character mode retains the 320-to-512 MiB
Ultra override. Unknown tiers and smaller/inactive chunks retain native limits.
Both improvements off preserves the original registers and spill exactly.
No shared pool global is overwritten, no worker calls native renderer code,
and no new per-frame scans, allocations or locks are introduced by the detour.

The native builder still computes the actual resource requirements. At 19528E0
it compares those requirements with its existing allocation; its grow branch
adds 8 MiB and calls 1601360 at 195293A to resize through the native pool owner.
The correction does not allocate 512 MiB eagerly or claim that much free VRAM.
Native tier downsizing, resource size calculation and the 4096 sunlight cap
remain. Four extra guards cover the chunk load/spill/comparison and resize call.

The isolated real-MinHook U4 fixture covers 96 tier/chunk/toggle combinations,
including a 256 MiB request that fits Ultra after a prior 24 MiB chunk but must
still downsize on the 160 MiB lower tier. All 2,988 U4 assertions, rollback and
12 changed-guard rejection cases pass. The actual binary guard verifier passes.
This is a code-level correction; actual texture sizes, appearance, allocation
success and frame-time impact still require a later authorized game check.

No U4 caster-distance bypass is claimed. The LL caster addresses below must not
be copied into U4. The remaining document describes the accepted LL path and
its historical evidence.

September 20, 2026: the author reported an improvement and authorized release
1.0.6, including ledge hip follow. Build/installation/live receipts are in staging
`Verification/Shadows-20260920`; packaging evidence is in `Verification/Nexus-1.0.6`.
This acceptance does not claim every shadow disappearance was eliminated.

## Player behavior

Photo Studio > Image quality > **High-quality environmental shadows** is a
live, saved, opt-in checkbox. Its INI key is
`[ImageQuality] HighQualityEnvironmentalShadows`, default `false` in both builds.
Use the game's Ultra Shadows preset for the largest native allocation.
Turning the option off restores the original scene allocation and caster tests
on subsequent native calls. No shared scene settings are overwritten.

The option has two effects:

- Use the engine's maximum base sunlight-map size rather than each scene's
  smaller override. On the supported build the base ceiling is 2048; Ultra
  multiplies this by **1.5**, requesting **3072 x 3072** per sunlight-map slice
  before the native memory budget. The investigated scene requested 1280 base
  (1920 on Ultra). The later hard 4096 cap is retained; this does not request 4096.
- Skip the native sunlight caster-distance rejection in three submission paths.
  A caster is an object producing a shadow, including scenery outside the camera
  view. This addresses one possible cause of shadows disappearing as the camera
  turns. Existing shadow-frustum tests, mesh visibility and draw submission remain.

Higher resolution and more casters cost GPU time/memory. There are no per-frame
scans, allocations, locks or shared scene-property writes in this adapter. The allocator may
resize its own resources when the requested size changes. Existing memory-budget
fallback remains authoritative.

This is not infinite-distance or equal-detail-at-every-distance rendering. The
game still divides sunlight coverage into cascades, and the farther cascades
cover more world space. Overall range, cascade splits, geometry LOD, artificial
light shadows and filtering are unchanged. The supplied recordings demonstrate
the symptoms; they do not prove this candidate resolves every cause.

## Sharper character shadows - candidate awaiting visual acceptance

A separate **Sharper character shadows** checkbox uses saved key
`[ImageQuality] HighQualityCharacterShadows`, default false in both builds.
It works independently of the environmental option, so its extra cost can be
disabled without losing the already accepted distant-shadow behavior.

- In Ultra Shadows only, request 4096 x 4096 sunlight slices. These maps include
  Chloe and scenery; this is not an actor-isolated effect. The engine's 4096
  limit, cascade coverage, LOD, filtering and frustum selection remain intact.
- Raise only the native Ultra shadow-pool ceiling from 320 to 512 MiB, allowing
  more of that resolution to survive. The 160 MiB lower tier is unchanged.
  This is a ceiling, not a guaranteed allocation or a VRAM availability claim.
  The native resource-size calculation and iterative downsize loop still run.
- Publish native ambient resolution mode 0 (full resolution) in each frame's
  setup. The engine normally uses mode 1 (half width/height) in the observed
  Ultra scene, or mode 2 (quarter width/height) on lower settings. Allocator,
  rendering and upscale consumers all read the same frame-owned mode.

Expect increased GPU work, particularly the full-resolution ambient pass.
This does not remove perspective/cascade limits or promise perfect shadows.
Do not expand the hard size limit, disable budget fallback or force shared
material/actor LOD ranges to hide a remaining artifact.

The three extra hooks are:

| RVA | Contract |
| --- | --- |
| 1664992 | Ultra-only size clamp: replace ECX with 4096, replay native MOV/CMP. |
| 1664E59 | After native tier selection: replace RCX=320 MiB with 512 MiB, replay LEA/store. |
| 149C9A | After native mode conversion: replace EAX with 0, replay frame+1151C store. |

The incoming flags and all unrelated registers/SIMD state are preserved.
The last store owns per-frame output; shared properties at frame+10920 are
never changed. Mode semantics are established by allocator 1664831..1664869:
0 retains full dimensions, 1 rounds/halves, 2 rounds/quarters. Downstream
174AE03, 174FC30 and 17507A0 read this published mode. The pre-change live
capture had effective mode 1 and scene mode 2. Resource dimensions vary with
scene load; diagnostics must verify actual allocations, not only the request.

Evidence: `Verification/Unsupported-Hang-20260920/character-native-contract.json`
checks all eleven guards against the SHA-pinned PE. The same directory holds
build receipts, fixtures and read-only live observations. Require matching
scene/angle off/on, frame-time judgment, toggle-off and restart checks before
promoting this extra option into the public release.

## Supported native contract

Only Lost Legacy `tll.exe`, SHA256
`D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A`.
Do not reuse these RVAs for Uncharted 4 or a different executable.

`native_shadow_resolution.hpp` owns installation/validation and the requested
state. `native_shadow_resolution_hook.S` owns the seven leaf detours. The UI only
publishes an aligned atomic flag. Native rendering callbacks apply the choice;
no worker thread invokes engine functions or writes render-property objects.

The native allocator starting at RVA `1664650` reads frame properties through
`frame+10920`. Property `+2DC` is `shadow:sun-shadow-size-override`; global
`668ACE4` is the base ceiling. Hook `16648D3` runs after the VEX conversion at
`16648CE`: substitute RAX from the already valid ceiling in XMM3, then replay
the native TEST/JZ using MinHook. All other GPR and SIMD registers are retained.
The existing preset path (graphics config `frame+10928`, quality `+3D8`), hard
4096 limit and memory budget execute normally. Do not move the hook onto the
VEX instruction: the bundled MinHook decoder cannot relocate it.

Three caster paths read `shadow:enable-cast-distance-culling`, property `+2D4`:

| Hook RVA | Native property register | Native JE target |
| --- | --- | --- |
| 1887878 | RAX | 1887962 |
| 1A2E242 | RAX | 1A2E2DA |
| 1AEB470 | RCX | 1AEB5E7 |

Enabled detours emulate the flags of comparing the disabled setting with zero
and resume at the native JE. Disabled detours replay the original CMP through
MinHook. No register values or scene-property bytes change. Broad shadow-frustum
classification runs before these sites. The separate force-all-casters switch
and ordinary camera visibility controls are untouched.

Installation checks the exact host hash and eleven byte guards, creates all seven
hooks, pins the module, sets continuations, and only then enables the requested
override. A creation/enabling failure removes newly installed hooks and leaves
the UI unavailable. The module is process-lifetime, like the other adapters.

## Verification and recovery

Run `tests/run_shadow_resolution_tests.ps1`. It uses real MinHook against a
private executable fixture: both resolution TEST/JZ paths; scene sizes including
zero; repeated on/off; all three caster paths with native culling on/off; GPR,
SIMD and flag preservation; rejection of each changed guard; partial-install
rollback when another hook owns the last site. There are 2,286 assertions total, including the additional character-shadow
paths, independent toggle combinations, native frame stores and bounded budget.
`Verification/Shadows-20260920/native-contract.json` records the actual supported
PE byte comparison and the Ultra multiplier, independently of the fixtures.

In-game acceptance still requires the same scene/camera angle with the option
off/on, distant ground/foliage shadow detail, the disappearing tree shadow from
Screen recording (30), frame time, and persistence across restart. Background
diagnostics can inspect the live map descriptor and installed hooks without
controlling gameplay. A compiled fixture does not establish visual success.

To revert the behavior, uncheck the option. To revert the candidate binary,
close Lost Legacy and restore the exact previous addon recorded in the dated
installation receipt. Leave INIs, saves, libraries and the companion Gear addon
unchanged. Source/binary originals are in staging
`Backups/2026-09-20-Before-Max-Sun-Shadows`.
# Current U4 cascade candidate

The September 26 candidate additionally extends close U4 cascade coverage,
adds exact-shader transition blending and makes the U4 environmental Ultra
request use the 4096 tier. See [SHADOW-CASCADE-BLEND.md](SHADOW-CASCADE-BLEND.md)
for the current implementation, offline evidence and open in-game acceptance.
Older coverage/cascade limitations below describe the preceding resolution-only
implementation. Lost Legacy behavior remains as documented below.

