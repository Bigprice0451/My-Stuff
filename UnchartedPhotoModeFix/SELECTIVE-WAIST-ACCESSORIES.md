# Selective waist accessories (1.0.13)

The existing master switch has six saved children: pouch, pistol holster, rope
coil, grappling hook, flashlight and piton. Checked means hidden. Master ON
shows all children checked and disabled without overwriting their preferences;
OFF restores individual choices. All seven settings survive restarts. Existing
holstered-weapon and Photo Mode held-weapon switches remain independent.

Gear owns settings and controls in both ReShade locations. New [Gear] keys are
HidePouch, HidePistolHolster, HideRopeCoil, HideGrapplingHook, HideFlashlight and
HidePiton, all defaulting off. The master retains its HideStowedGear migration.
INI writes precede atomic changes; failed writes retain native state and show
the existing error. Master override never rewrites the six individual keys.

The shared waist_accessories.hpp fixes uint32 mask bits: pouch 0, holster 1,
rope coil 2, hook 3, flashlight 4, piton 5. WaistHiddenMaskV1 exports the effective
mask, zero until ready. WaistHiddenV1 remains the legacy master bool. Photo
Studio prefers the mask export and falls back to the legacy bool. Install the
paired addons for selective control of the embedded body pieces.

Existing guarded controllers, attachment tags and ownership checks are intact.
Rope-coil and piton paths check their own bits. Stowed flashlight/controller
and flashlightAttach check flashlight; ropeAttach checks hook. Held traversal
tools, unknown attachments and other characters retain native visibility.

The existing frame-copy hook classifies exact body names into separate masks:
pouch_bottom_lod0, chloe_gun_holster, rope_hook_lod0, with existing LOD suffixes.
The bounded per-thread cache stores all three masks together; changing a choice
does not reread metadata. Selected categories are removed only from the fresh
native frame. Both hide and show submit dirty bit 0x4. No new hook, worker,
per-frame allocation or write to source geometry, inventory or transforms.

Validation: 10,692 dynamic policy checks, 10,843 body-mask checks (including the
actual hash-checked native consumer), 192 real ImGui checkbox/persistence checks.
The latter cover disabled checked children, restored choices and failed saves.
Run UnchartedChloeGear/build.ps1 and the Photo component's body-visibility test
runner. The hidden package host also calls the selective and legacy exports.
Offline checks remain distinct from live outfit/scene appearance.
