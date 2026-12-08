# 1.0.13 selective controls

See [selective waist maintenance](SELECTIVE-WAIST-ACCESSORIES.md). Native
ownership, restoration and asset-preservation contracts below remain.

# Equipment visibility integration, updated September 12, 2026

Three independent preferences live in UnchartedChloeGear.ini [Gear]:
HideWaistAccessories, HideHolsteredWeapons and HideHeldWeaponInPhotoMode.
Missing waist/holstered keys inherit the old HideStowedGear choice. Fresh
installs default all three to 0. Held hiding also checks native Photo Mode
state on every visibility callback and releases automatically outside it.
UI changes write the INI before publishing atomics; failed writes are shown.
Photo Studio > Character calls the companion's DrawControlsV1 export so
there is one owner of settings, labels and validation, even with two panels.

## Dynamic equipment

Gear keeps the existing native inheritance hook at tll RVA 1754DA0. It runs
the original first, then filters only generation-checked Chloe-owned items.
ProcessWeapon (vtable 2A9BF48) is distinct from ProcessWeaponBase (2A9A630),
which includes the grappling hook. Held-gun hiding never targets active tools.
Pistol gun_holster 555EFB8D and rifle targSpineProp 00AD047A, plus carried C4
754D9C3B, use the holstered preference. Waist tools use their verified controller,
parent and attachment paths. Unknown attachments and other characters stay native.
No inventory, ammunition, attachment transforms or original own masks change.
Next native inheritance restores visibility when a preference/attachment changes.

## Fixed waist pieces embedded in the body

Photo Studio owns the single existing 1930990 render-instance copy hook, shared
with optional model-detail range adjustment. Gear exports WaistHiddenV1; its
module is pinned before caching the query. Hook installation is independent of
the model-detail checkbox. With Gear connected, both ON and OFF frames pass
through the body filter; OFF must restore a previously hidden native instance.
Without Gear or model detail requested, the hook exits immediately after the
original. All adapters retain exact executable/signature checks.

Native constructor 192E590 stores a GeometryDesc holder at source+1B0 and
initializes source+58..+77 as a 256-bit submesh mask. Copy 1930990 places the
first mask word in the freshly allocated per-frame record+38. The native LOD
builder 1880060 indexes LODDesc+18 entries by ordinal and resolves global mesh
indices into GeometryDesc+28 with stride B0. The filter clears only the selected
bits of the copied first word; source masks and source geometry remain intact.
It also sets bit 2 (`0x4`) in per-frame `+8`, the native submesh-visibility dirty
flag. Consumer `1930F80`, called at `18418EE` with the source and its matching
triple-buffered frame, checks that flag at `193147A`. Only then does its loop
at `19314B0` copy each LOD ordinal into SubMeshInstance `+20` bit 17 (`0x20000`).
The adapter never directly writes those renderer-owned instance flags.

This fixes the C3B0 regression: live `before-frames.json` captured the correct
hidden masks for all four body LODs, but dirty flags were zero and all rendered
parts still had bit 17 set. A mask-only fixture had missed the consumer contract.
Startup now checks the dirty gate and mask-to-instance instructions as well.

OFF frames retain the complete native mask and set the same dirty flag. This
restores only native visibility, including any parts the game itself keeps hidden.
The flag is submitted each frame, avoiding cross-worker state, stale pointers,
toggle timers and missed restoration after LOD changes. Only recognized body
LODs incur the native flag loop (64 submeshes total across Chloe's four LODs);
head and unrelated meshes receive no extra dirty flags. No new hook, worker,
per-frame allocation, disk operation or metadata scan is introduced.
Original Chloe LODs contain 18/17/16/13 parts, within that word. Larger custom
LODs (>64), malformed layouts and unrecognized names fail open.

Whole parent Maya names identify rope_hook_lod0, pouch_bottom_lod0 and
chloe_gun_holster, optionally suffixed _LOD1.._LOD3. Other clothing, watch, head
and body parts remain untouched. Original asset metadata confirmed 17 matching
parts: LOD ordinals [0,1,2,6,12], [3,8,14,15,16], [0,1,2,5,10], [2,7].
No game asset is shipped. Outfit mods with different part names are unsupported.

Each renderer thread owns an eight-entry bounded metadata cache keyed by
geometry identity, player generation and LOD. No cached game pointer is
subsequently dereferenced: cache hits return only the bitmask. Cold parsing
uses guarded bounded reads; hot hits use no strings, allocation or lock.
Unsupported metadata is negatively cached for that identity/generation to avoid
repeated expensive reads. Engine-owned object fields are borrowed only during
the original frame-copy callback, as in the existing model-detail adapter.

## Validation and limits

Policy tests exhaust all three preferences, Photo Mode and weapon/tool type.
Body fixtures cover LOD ordinal mapping, malformed/unreadable metadata, ownership,
source preservation, native-hidden bits and 10,000 cache hits without rereads.
The regression fixture additionally executes the actual hash-checked native
consumer block `193147A..193150E` in its own process. It first reproduces the
old stale-visibility failure, then checks hide, show, repeated toggles, native
hidden parts, untouched clothing and preservation of other instance flags.
`tests/run_body_gear_visibility_tests.ps1` runs this fixture and is included in
the ordinary full build. It never attaches to or changes the running game.
Existing model-detail and camera native-call fixtures pass. These checks do not
prove visual results for every outfit or scene; the user requested to perform
in-game equipment acceptance himself. Retained cameras are previously accepted.
The user confirmed the E6D9 correction works on September 12 and authorized
promotion to 1.0.1. Release source: `ReleaseWorkspace/2026-09-12-Nexus-1.0.1`.
Evidence is in staging `Verification/Waist-20260912`; acceptance and packaging
receipts are in `Verification/Nexus-1.0.1`. No broader outfit/scene validation is implied.

## Local migration and recovery

The development install previously zeroed triangles in actor77/chloe.pak.
A visibility switch cannot restore those triangles. With the game closed,
replace ONLY the known mesh-only variant (SHA256 39C538B186065D3901D77B61FA8C533E7A91FA3066F23DFD8A724E9EC4C59F0A)
with its preserved original (38FAB45158B9210988771EC81FB7491B0714F6B8D4DEFD3D583F6636308B01D6),
after making a checked backup. Preserve the remaining loose actor bundle and
all unrelated mods. Never overwrite an unknown current asset or redistribute
this game file. Public vanilla installations need no asset migration.

The release installer backs up add-ons separately and preserves personal INIs.
Disable both new hiding settings to return to normal game rendering. Restore
backup receipts with the game closed to roll back; no process-memory restoration
or old live pointer is needed. Keep the two add-ons from the same release.
