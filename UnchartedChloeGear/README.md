# 1.0.13 selective controls

See [shared maintenance](../UnchartedPhotoModeFix/SELECTIVE-WAIST-ACCESSORIES.md).

# Current release: three independent equipment switches

See [the implementation and recovery guide](../UnchartedPhotoModeFix/EQUIPMENT-VISIBILITY.md).
This September 11 release has independently persisted waist accessories,
holstered guns (pistol/back weapon), and held gun in Photo Mode choices. The
shared panel appears in Photo Studio > Character and in this companion's
ReShade panel. There is no separate Save button. Turning a choice off returns
to the game's current native visibility; it never forces hidden/deleted objects on.

Missing new keys inherit the earlier HideStowedGear setting for upgrades.
Public defaults show all equipment. Fixed waist mesh filtering needs the matching
Photo Studio add-on; dynamic equipment filtering is owned here. Existing
hair/necklace visibility uses the original callback bridge unchanged.

`Restore-OriginalWaistMesh.ps1` is a local migration utility for the known old
mesh-only body patch. It checksum-checks both assets and makes an atomic backup.
It is never bundled with game assets or automatically applied to Nexus users.

Release policy tests pass 324 cases; the new switches await the user's visual
acceptance. Native camera/model/body-mask and installer tests are recorded in
the release workspace. The older evidence below describes its original builds,
not a new in-game certification of this release.

## Historical integration and verified native layout

## Photo accessory visibility bridge, September 7 source update

Photo Studio now shares this add-on's existing visibility hook through
`UnchartedChloeGear_RegisterAccessoryVisibilityV1`. Photo Studio supplies only a
freshly owner/generation-checked predicate for its explicitly hidden, frozen Chloe
hair/necklace. Gear calls it after native inheritance and uses the same derived
mask filtering already owned here. No second hook, global visibility flag or
mesh scaling is used. The predicate and both modules remain pinned until exit.
With no registered predicate the existing equipment behavior is unchanged.
Turning equipment filtering off does not change independent accessory choices;
native physics, attachment and own visibility masks remain untouched.

`build.ps1 -CompileOnly` compiles without running the existing policy tests;
the default build continues running them. The user requested manual acceptance
for this update. Build B5AA904F compiled warning-clean; its new live Hide/Show
behavior has not been tested. Installation is recorded separately by Photo
Studio's multi-add-on release. Preserve both add-ons and the existing gear INI
when rolling back. See `../UnchartedPhotoModeFix/ACCESSORY-CONTROLS.md`.

Installed; the earlier 570B version passed Chapter 3 gameplay and Photo Mode.
The D0B5 Chapter 7 extension passed stowed/held rifle, active rope and piton checks.
Active flashlight, C4 use and gallery acceptance are still pending.
The release now uses Photo Studio's reversible body submesh mask. The old mesh-only patch must be restored to the original asset to make Show work.
It never replaces a shared weapon/tool PAK or changes a skeleton.

## Scope and architecture

Only Lost Legacy tll.exe SHA256
`D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A`
is accepted, followed by an exact native function signature check. Startup in
the collection launcher or another build does nothing.

The native visibility-parent update at RVA `1754DA0` reconstructs controller
`+1D` from its parent's current masks, then updates all allocated LOD draws.
The hook calls that original routine first. For a positively identified stowed
Chloe item, it clears only the derived parent mask and resulting draw masks.
Other native visibility writers also use this mask. Own visibility masks,
photo hide-character controls, simulation and attachment state are untouched.

Each invocation resolves the current generation-checked engine handles again.
There are no cached entity pointers, old byte snapshots, worker-thread engine
calls or per-frame heap scans. When ownership/attachment changes, the original
routine naturally reconstructs visibility; the filter never forces an item on.

Current supported owner is Player / Chloe art `3F334972`. Its verified weapon
controller and parent attachment table identify `gun_holster` and `ropeAttach`.
`rightHand` and `leftHand` are included only for a verified ProcessWeapon while the separate held-weapon preference and Photo Mode are both active. Unknown attachment tags remain excluded. The separate
ProcessRopeCoil handle in Chloe's grapple controller identifies the stored coil.
The flashlight global handle at RVA 3ECEA68 is also guarded by Chloe's flashlight
controller (Player +1FF0, vtable 2A23EA8, owner +8), entity vtable 2B9D060, art
6CC50261, parent +4E0 and attachment tag. Native state update E35FB0 uses
flashlightAttach when stowed and the controller's +1A0 hand tag when active.
The Chapter 7 extension below covers stowed rifles, C4 and the owned piton.
Gallery-specific ownership is not yet covered.
Offset/disassembly evidence is documented in `../ChloeGear/README.md`.

## Build and dependencies

Run `build.ps1 -Compiler <absolute LLVM-MinGW x64 clang++ path>`. Policy checks
run before compilation. The build uses the existing neighboring camera project's
ReShade 6.8 and matching ImGui headers. Runtime needs only this add-on, Windows
and the already installed full ReShade add-on loader.

MinHook 1.3.4 is vendored unmodified under `third_party/minhook-1.3.4` with its
license. It provides instruction relocation and suspended-thread instruction
pointer adjustment, avoiding a new handwritten detour implementation.
Upstream: https://github.com/TsudaKageyu/minhook/tree/v1.3.4
The original source ZIP SHA256 is
`172708123DAA0C98D20D3A980B16A50BE14AF243DC95DEE6F79C24193AD010E4`.

## Install, controls and recovery

Close the game normally first. Place `build/UnchartedChloeGear.addon64` and
`UnchartedChloeGear.ini` beside tll.exe. In ReShade Home > Add-ons, the
Chloe Equipment Visibility panel offers a live checkbox and separate save
button. This controls carried instances; the independent body mesh patch has
its own rollback. `UnchartedChloeGear.log` records the most recent tll.exe PID
and initialization result. The panel counts filtered visibility updates.

The installed callback pins its module for the game process lifetime; replacing
or removing it requires a normal game exit. To undo it, with the game closed,
move this add-on and INI into a dated backup directory. No save file is modified.

## Required live checks

Stowed/held transitions, toggle off/on, NPC comparison, Photo Mode, cutscene
entry/exit, chapter reload and all LOD masks must be observed before release.
No diagnostic capture is part of the likeness training dataset.

## Recorded Chapter 3 verification, 2026-09-05

Installed build SHA256 570BB5913582A40C6CE1FD825F02225CD4308080FEB1D6674669DDFCF5586BBE.
A normal Steam launch (PID 88568, skiplogos command line) loaded the full stack.
All four stowed items hid in gameplay and Photo Mode. The live option restored
all four, then hid them again and saved successfully. Read-only snapshots show
22 allocated LOD observations across hide/restore; every native own mask stayed
255. Equipping weapon 1 changed the pistol to rightHand and restored its three
LOD masks to 255 while the hook, coil and flashlight remained hidden. Photo Mode
exit resumed native gameplay. These are live observations, not only unit tests.

Evidence JSON and three untouched, visually reviewed native 3440x1440 PNGs are
under Evidence, with source paths/hashes in chapter3-native-capture-manifest.json.
The older A0D7 snapshot covers the earlier version without flashlight support.
Do not interpret it as proof of the current build's additional flashlight path.

Run read_player_gear.py PID MODULE_BASE --output NEW_JSON_PATH to reproduce a
bounded read-only snapshot in paused gameplay/Photo Mode. It validates the
installed executable path/hash and native signatures, opens no write access,
and refuses to overwrite an existing evidence file. Refresh PID/base after
restart and resolve all object links afresh after chapter or Photo Mode changes.

## Chapter 7 extension under live validation

Build D0B5D01302E818CB4141A14BF1546738657DFCDCC9DB7BACAA8E9D7D6C8A1B00
adds the observed stowed rifle (targSpineProp tag 00AD047A), carried C4 pack
(tag 754D9C3B), and a separately owned holstered piton. The asset hashes map
to qbz-95-rifle A99E5C9F and c4-pack-small 872D723E in OriginalActor77; the
carried explosive was initially described visually as a grenade, corrected by
its actual asset identity. Fourteen policy cases and the warning-clean build pass.
The earlier Chapter 7 inventory evidence is explicitly from 570B, before this
extension; it proves why these three additional paths were necessary.

Piton ownership: Player +1FC0 controller vtable 2A34280, owner +8; Player +1B10
prop table vtable 2904088, count +58, entries +60, stride 28 hex. Resolve each
entry's generation-checked indirect handle at +8. The alias object at +20 points
to a string at +20. Only exact piton-holstered / piton-holstered-2 aliases with
PropPiton vtable 290DB20, art 43C7CA77, parent Player and observed stowed
attachment tag 7FE3861A qualify. Hand aliases and unknown tags remain visible.
These are fresh bounded reads, not native getter calls: native lookup 1E62AE0
has a state-mutating fallback. No entity address is retained between callbacks.

A 31-file, 6,459,276-byte save snapshot was made before Chapter 7 selection at
../Verification/2026-09-05/Saves-before-chapter7-gear-test. Only the separate
September 5 test slot was selected for overwrite; earlier user slots remain.

Chapter 7 D0B5 current-build verification: normal Steam launch PID 96780,
seven stowed items hidden in the opening cutscene and Photo Mode, restored
through the live switch, then hidden again and saved. Read-only hide/off JSONs
prove 38 allocated LOD observations with every native own/entry mask unchanged.
Two untouched 3440x1440 PNGs were visually reviewed: Chloe's carried equipment
changes while Nadine's visible pistol/rope remain. Manifest:
Evidence/chapter7-native-capture-manifest.json. These are diagnostic only.

The current D0B5 rifle transition also passes: read-only drawn-rifle-timed.json
records rightHand with native own, inherited and all three allocated LOD masks
255. Native capture 06-chapter7-drawn-rifle-visible.png was visually reviewed.
Actual aiming, firing, automatic reload and climbing through the initial
Chapter 7 scripted collapse were observed with the stowed gear filter enabled.
Active flashlight and C4 still need distinct live observations.

## Chapter 5 active rope verification

The same installed D0B5 build and PID 96780 passed rope deployment and a
suspended swing at the first Chapter 5 tree. The deployed procedural rope,
hand grip and moving loose rope loop remain visible while the separate stored
coil and other stowed equipment remain hidden. Native own masks were unchanged.
The thrown hook is subsequently hidden by the game's own entry masks; the
filter does not force it visible. Nadine's carried equipment is unchanged.

Evidence/2026-09-05-chapter5-rope-deployed.json and the corresponding rope-swing
JSON record fresh generation-checked ownership and native/derived LOD masks.
Untouched, visually reviewed 3440x1440 native PNGs 07 and 08 are listed with
source paths and SHA256 parity in chapter5-native-capture-manifest.json.
These are diagnostic captures only, not accepted likeness training images.

At the first piton wall after that crossing, the native jump/F activation
created piton-right on rightHand with own/inherited masks and both allocated
LOD draw masks 255. All five other stowed items retained derived masks 0.
The orange-handled steel piton is visibly in Chloe's raised hand against the
wall. Evidence/2026-09-05-chapter5-active-piton.json and native PNG 09 record
this transition. PNG 09 includes Photo Mode settings and is explicitly a UI
diagnostic, not a clean likeness reference. Its native dimensions are 3440x1440.
