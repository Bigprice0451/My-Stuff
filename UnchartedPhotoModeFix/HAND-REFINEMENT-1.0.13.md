# Hand refinement (1.0.13)

Thumb spread now mirrors with hand side, matching Bend; Twist keeps its existing
sign. Previously right-hand Claw, Shaka, Thumb out, Finger gun and Spread fingers
used the wrong spread direction. Native-bind fingertip symmetry across both
hands is now checked for all 18 gestures.

The fully closed index uses 90/100/80 degrees of flexion plus 10 degrees inward
side movement. The old uniform 80/90/70 curve left that digit away from the palm.
The correction fades in from 70% to full index curl. Open, pointing and Claw
finger articulation therefore remains unchanged. Other digits and thumb curls
retain their old values. Reusable source angles live in hand_pose_presets.hpp;
the game adapter retains the named source/native conversion.

tests/export_hand_pose_fixture.cpp exports all gestures against the original
native bind. Read-only native hierarchy math and the original archived hand
mesh produced before/after predictions in three views per hand. Evidence:
staging Verification/PhotoStudio-Selective-Gear-Hands-20260922, including
review_hand_surfaces.py and hands-before.png / hands-final.png. These predictions
do not certify the live textured result.

275,348 hand checks and 239 capture workflow checks passed: finger-only scope,
mirroring, limits, locks, Undo, reset and stale state. Reapply a preset to use
its updated shape. Existing custom saves and locked shapes are not rewritten.
