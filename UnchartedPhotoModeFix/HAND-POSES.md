# 1.0.13 hand refinements

See [finger tuck and thumb mirroring](HAND-REFINEMENT-1.0.13.md).

# 1.0.11 hand capture and locks

The dedicated hand dropdown is now inside Pose editor. Independent shape locks
retain exact local finger rotations across body changes, Reset and Undo. See
[implementation and capture repair](PHOTO-MENU-AND-HAND-LOCKS.md) for lifecycle,
input ownership, native padding validation and the remaining gameplay gate.

# Hand poses

Photo Studio > Pose editor > Hand poses applies a selected gesture to Left, Right or Both
hands. The preset changes finger rotations only. Wrist, arm, root, expression,
translations and scales are preserved. Gesture direction follows the wrist;
use Pose editor to turn the hand or refine individual fingers.

If a library/custom body pose is already selected, apply to that pose. Otherwise
the panel requests one complete frozen native body/finger frame and queues that
same pose through Runtime before applying the gesture. It does not create a
disk file, export to DAZ or replace the body with a catalog pose. Scene epoch,
capture identity, pose receipt/revision and a three-second deadline prevent late
edits from targeting a different selection. Unpausing cancels pending work.

Each preset is one Undo step. Reset selected hands copies their starting finger
quaternions exactly. Pin conflicts reject the entire edit: no IK compensation
may move the body or the other hand to accommodate a gesture. Existing custom
joint limits apply. Finished poses can be saved through the existing Pose editor.

`hand_pose_presets.hpp` contains authored curl/spread values in Genesis 9 source
space. `Workspace::apply_hand_pose` owns conversion using the established named
finger groups and source/native bind mapping. Keep game addresses out of the
reusable preset data. These data do not assert DAZ 4.24 visual validation.

The body adapter accepts the two observed Chloe player types (3F334972 and
1AF14BC6) only with the existing exact 4B0F5DE3 hierarchy and lifetime guards.
Native capture additionally compares all 430 bind inputs byte for byte.
Chapter 2 cloth and accessory layouts are not enabled by this change.

`tests/run_hand_pose_tests.ps1` checks all 18 presets on each side, exact
unselected-joint/translation/scale preservation, reset, Undo, stale commands,
limits and locked fingertips. The ordinary build includes it. In-game visual
acceptance is still required; offline checks do not establish gesture appearance.
The production capture coordinator is also exercised through complete and
partial native receipts, scene changes, thaw, selection changes, timeouts and
rejections. `run_body_pose_tests.ps1` runs the native hook fixtures for both
supported player types; these fixtures are not gameplay acceptance.

## 1.0.10 integration

The public 1.0.9 source is the baseline. Only the hand subsystem was brought
forward; the additional eight body presets and pending camera work were not.
The existing source/native finger mapping and original 738 source IDs are
unchanged. Hand status/capture polling uses the lightweight guarded status API;
visible editor geometry and native pose consumption retain their original paths.
Run the release-level Test-HandsOptimization.ps1 for the self-contained native
fixture checks; the older full development suite also uses separate authoring
libraries that are not shipped in the player package.
