# Photo Studio 1.0.11 maintenance notes

This is one combined successor to 1.0.10-Combined, based on the preserved public
1.0.9. The prior sari gate, diagnostic idle work and Space-entry changes remain.
Do not replace the game build guard or use these addresses with Uncharted 4.

## Hand-only edits and locks

Photo Studio > Pose editor > Hand poses contains the dedicated gesture dropdown
and Left / Right / Both selection. There is no separate Hand poses tab.
Each hand owns exactly 19 named native finger inputs from the established rig.
Only quaternion components 4..7 change. Wrist, arms, root, translations, scales,
facial data and the unselected hand are outside the partial-pose operation.

`pose_editor::HandPoseLocks` stores two independent sets of local finger
quaternions. Locking snapshots the exact current bits without normalization.
Runtime copies these before replacing the editor, only within the same frozen
actor/session. Workspace overlays them after source selection and validated
record import. New wrist/root position and orientation therefore carry the
locked shape without making it follow the new preset's finger bend. Original
source records and imported disk records are never rewritten.

Hand presets skip locked hands; Reset and Undo retain their locked shape.
Manual finger edits and pin/IK solutions that would change a locked shape are
rejected atomically. Unlocking restores ordinary finger editing. Position pins
remain independent: they constrain a point, whereas shape locks constrain local
finger rotations. Thaw, Photo exit, explicit release and owner/epoch changes
clear shape locks. Lock switches are not persisted; saving a pose stores the
resulting finger shape through the existing pose format.

## Frozen-pose capture repair

The original path rejected any owned native transform whose unused SIMD W
padding differed from archive bind padding. Affine W=1 and scratch NaN in these
unused lanes are not changes to a rotation, translation or scale. Capture now
validates all actual transform components and canonicalizes only padding fields
3 and 11. Exact 430-input bind identity, owner, hierarchy, output lock, same-frame
body/finger segments, finite XYZ, unit scale and unit quaternion checks remain.
Native input buffers are read-only. Captured data still goes through the normal
frozen body publication and consumed-revision receipt before a hand edit.

Evidence came from the Chloe Performance Recorder session ending in b06e19:
it records the complete-frozen-pose error before gesture application. A bounded
read-only check verified the loaded personal addon/source and original bind;
native output contained noncanonical padding. That later snapshot was already
invalidated, so it does not identify the precise earlier rejection branch.
The padding defect and its repair are reproduced in leaf and hooked native
consumer fixtures. Reproduction of the original failure and visual acceptance
in the actual game remain open; do not report the fixture as gameplay proof.

## ReShade entry and camera controls

The two controls sit below the shortcut help and above Ultrawide. Photo Mode
is a transient command, not a saved auto-entry preference. Its checkbox reports
the actual native active flag. The UI queues copied target/focus/time values;
the scheduled Photo update consumes the request once with a two-second lease,
foreground/native-menu checks and the existing verified native entry path.
Exit uses the guarded native availability path, preserving normal exit barriers.
Native refusal leaves the actual checkbox state and shows a short retry message.

Menu entry hides the native UI once through the existing H query caller.
Subsequent H presses remain native. This entry does not acquire the separate
Space-hidden-pause ownership or change its saved preference. A concurrent real
F6 retains native behavior. No synthetic key injection or native entry/exit
call occurs on the ReShade thread.

`[FreeCamera] AllowControlsWithReShade=0` is the new saved default. When enabled,
the overlay copies ordinary WASD/Q/E, Shift and mouse-look intent only outside
windows, active widgets, text editing and owned editor pointers. The existing
camera input channel drains mouse motion once and rejects stale (250 ms),
wrong-focus or wrong-epoch input. Opening/closing the overlay or toggling the
option clears pending motion. Native Photo UI retains priority while visible.
Existing marker-camera controls still own their route, including middle-drag
pan at the marker depth. Native camera math and button assignments are unchanged.

## Verification and recovery

Run the parent Test-HandsOptimization.ps1 and BUILDING.md procedure. Hand tests
check exact unselected bytes, separate locks, body imports, Reset, Undo and
unlock. Both supported actor fixtures exercise retained shape publication and
noncanonical padding through the hooked native consumer. Cutscene input tests
exercise ReShade entry/exit/refusal, focus, timeout, native-menu cancellation,
thread isolation, native H and F6 precedence. Camera policy/channel tests cover
widget ownership, motion draining and expiry. The hidden package host verifies
loading and existing file preservation; it is not a Lost Legacy session.

The public ZIP contains no active INI or saved-pose files. Prior 1.0.9 and
1.0.10-Combined ZIP/source seals remain the rollback references. Consult the
parent RELEASE-1.0.11.json for exact hashes and verification locations.
