# Release 1.0.13

[Camera shortcut, temporary exploration view and cutscene hold](CAMERA-SHORTCUT.md).

[Individual equipment](SELECTIVE-WAIST-ACCESSORIES.md) and
[hand refinements](HAND-REFINEMENT-1.0.13.md), with all combined features retained.

# Release 1.0.12 navigation

Saved dropdown-only section ordering and Reset to default order. See
[maintenance and verification](PHOTO-STUDIO-NAVIGATION.md). All existing
combined functionality below is retained.

# Release 1.0.11 combined candidate

Hand poses now lives inside Pose editor, with independent finger-shape locks.
Photo Studio also has native Photo entry/exit with the game UI hidden and an
optional camera-with-ReShade switch. The frozen-pose capture path accepts
non-pose SIMD padding without relaxing actual transform checks.

See [maintenance notes](PHOTO-MENU-AND-HAND-LOCKS.md) and the parent
RELEASE-1.0.11.json. All prior combined optimizations remain. Offline checks
are separate from the author's gameplay and visual review.

# Release 1.0.10 combined candidate - hands, sari, input and overhead

Based on isolated public 1.0.9, preserving the sari camera switch. Hand poses
adds 18 gestures for Left, Right or Both, current-pose capture, Reset and Undo.
The existing 738 body poses and 109 expressions remain unchanged. No pending
sign-traversal work or additional body-pose catalog entries are included.

See [hand behavior](HAND-POSES.md) and [optimization scope](OPTIMIZATION-1.0.10.md).
Build and repeat the offline tests from the parent release's BUILDING.md.
Gameplay and final visual acceptance belong to the user; no game was launched.

# Historical candidate - optional interaction cameras (September 21, 2026)

Separate saved camera options now cover shrine inspection, map writing, shrine
levers and phone photos. Crouching uses the game's native camera; the custom
crouch option has been retired, including its old saved setting. Framing for
the remaining options follows the recorded references; the
outdoor lever eases back before the next authored shot. Existing accepted action
cameras are preserved. See [selectors, transitions and verification](INTERACTION-CAMERAS.md).
This candidate awaits gameplay acceptance; the approved 1.0.6 archive is retained.

# Earlier candidate - camera-entry presentation stalls (September 20, 2026)

Removed routine camera activation logging from the render callback after a
gameplay recording exposed stalls on its one-second schedule. See
[camera performance](CAMERA-PERFORMANCE.md). Camera geometry and settings
are unchanged. This candidate has not replaced the approved 1.0.6 archive.

# Release 1.0.6 - environmental shadows and ledge hip follow

The author reported improved environmental shadows, approved release, and
explicitly included the improved ledge/hanging hip-follow camera. Shadow quality
is a saved opt-in Image quality checkbox; ledge follow uses the existing camera
switch. See [shadow behavior and native contract](SHADOW-RESOLUTION.md) and
[ledge camera ownership](LEDGE-HIP-FOLLOW.md). The release record and build steps
are in staging `ReleaseWorkspace/2026-09-20-Nexus-1.0.6`.

The entries below describe earlier releases and their evidence.

# Public release source: live ultrawide and controls / Nexus 1.0.5 (September 20, 2026)

This revision adds an independent saved ultrawide toggle for 3440 x 1440 and
2560 x 1080, live cutscene bar removal, a small main-camera visibility margin,
and automatic Photo Mode frame fitting. The prior external fix has been moved
out of the active local install and is not a release dependency.

The optional cutscene Space shortcut opens Photo Mode paused. Photo Studio
window movement no longer rewrites size or position mid-layout; Shift-drag
controls deliberate docking. Existing 1.0.4 Photo Mode/DOF/NPC hair/reset/frame
and ledge/hanging/lockpicking recentering improvements are retained.

Read [native ultrawide](ULTRAWIDE-NATIVE.md),
[shortcut and layout maintenance](CUTSCENE-SHORTCUT-AND-LAYOUT.md), and
[Photo Mode ownership](PHOTO-MODE-NATIVE.md). Build/package instructions are in
`ReleaseWorkspace/2026-09-20-Nexus-1.0.5/BUILDING.md` under staging. Current
acceptance and binary hashes belong in RELEASE-1.0.5; older records below are
historical, not the installed-build receipt.

# Historical baseline: 1.0.1 / E6D9 / Gear 30D5 (September 12, 2026)

The user confirmed the E6D9 pouch/empty-holster hide/show correction works and
authorized the Nexus package update. Version 1.0.1 contains the exact locally
accepted binary, the existing 738 poses and 109 expressions with thumbnails,
and the accepted camera changes. No ultrawide components are bundled; the
ineffective HDR highlight controller remains removed. Existing limitations
(Reattach, optional HUD fading and some facial shading) are not claimed fixed.

Authoritative release source and build instructions:
`ReleaseWorkspace/2026-09-12-Nexus-1.0.1/BUILDING.md` under the staging root.
Native waist visibility layout and regression:
`UnchartedPhotoModeFix/EQUIPMENT-VISIBILITY.md`.

Photo SHA256: `E6D96682C0C284B21EA311B0367562BDC584375A6DDBFEE1CFC1558999B8EA9E`
Gear SHA256: `30D58C0ECCB0FD4594B9D699EA03D374FEB88410800D85134725F6D447BC7EEF`

Local installation receipt: staging
`Backups/2026-09-12_E6D9-Local-Waist-Install/installation-verification.json`.
834 protected files were verified unchanged at installation. The previous
mesh-only waist patch was separately restored to the original asset; its
receipt remains in the game folder
`ChloeAddon-Backups/20260911-waist-geometry-restoration`.

Packaging does not modify the running game, saved preferences or personal
libraries. Evidence and the user's acceptance are in staging
`Verification/Waist-20260912` and `Verification/Nexus-1.0.1`.
The earlier 1.0.0 source/workspace and original ZIP remain recoverable.

Two earlier AAE7 sessions hit the native graphics-device-removal assertion at
RVA 1604944 before the equipment binaries were installed. This update does not
claim to fix that separate issue. See `Verification/Equipment-Release`.


### Additional 1.0.6 test build

The user confirmed that Sharper character shadows looks better. This separate
saved Image quality option increases sunlight resolution and ambient-shadow
resolution; use Ultra Shadows. It can increase GPU work and memory.

The high-hang camera still lingered around the hands, so the current candidate
also accelerates the Edge anchor's downward spring while keeping its horizontal
channels native. The accepted hip-follow offsets remain. Live timing acceptance
is pending. See LEDGE-HIP-FOLLOW.md and SHADOW-RESOLUTION.md.

**Space pauses cutscenes with menus hidden** now enters real Photo Mode, using
its native audio pause. H and Home reveal the usual options; poses, expressions,
lighting, camera controls and other normal tools remain available. Space exits
to the cutscene camera and resumes through normal cleanup. It is mutually
exclusive with the ordinary Space-to-Photo option; both can be off and the choice
saves. The previous clock-only pause had confirmed audio drift and was removed.
Live audio/camera-return testing is pending. See CUTSCENE-PAUSE.md.
