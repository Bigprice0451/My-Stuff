# Cutscene rotation correction, 1.0.14

The previous hold tracked the animated pelvis position but used animation data
+1C0 for rear direction. That root matrix can remain unchanged while a cutscene
turns Chloe's body. This revision rotates the existing rear-quarter offset by
the published pelvis world quaternion on every active callback. It does not
remember the entry heading or smooth against an obsolete heading.

## Native contract and coordinate basis

For the supported tll.exe SHA-256 D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A,
accessor RVA 1687BE0 reads the same cache+D8 + joint*32 as the established
1687C90 accessor. Position occupies bytes 0..15; XYZW world orientation occupies
16..31. The native accessor normalizes that quaternion. The cutscene path reads
the published 32-byte record together, rejects nonfinite/degenerate orientation,
and normalizes it. It never invokes the native solver. The position-only ledge
reader still reads exactly its original 16 bytes and does not require orientation.

The original chloe-base.pak SHA-256
13b24c6068d6ef42be0ca683be94d8d891477fa09dc2c8dd1de84672c37d5109
has pelvis bind world basis approximately diag(-1,0,0) with Y/Z exchanged and
negated: rows (-1,0,0), (0,0,-1), (0,-1,0). Thus character right is pelvis-local
-X, forward is -Y, and up is -Z. This mapping is derived from the original
hierarchy and recorded in the existing PoseLibrary/native-pose-format.json;
it is not an assumed +Z bone axis. Hierarchy ID, node count, locator identity,
publication bit, cache owner and actor generation guards are retained.

The target is pelvis minus 0.08 units along animated forward. The eye adds
0.45 right, 1.10 backward and 0.16 downward in that same animated basis. The
original authored lens remains intact. The look-at orientation retains the
existing world-up convention; yaw and pitch point at the moving rear target.
Full pelvis orientation carries the position offset through turns and leans.
Missing or invalid orientation preserves the authored camera instead of using
the potentially stale actor root. No clock, pose, animation, audio or actor is
written. Release behavior and the 1.7-second threshold are unchanged.

## Maintenance status

The existing interaction fixture now initializes the native pelvis orientation
and contains stationary-root 90/180/-90-degree turns plus invalid-orientation
fallback. It is provided for future maintenance, but was NOT run for this
revision because the author explicitly requested no testing. Only the production
addon was compiled (-CompileOnly -PerformanceCapture). Packaging/installation
compare file hashes; no runtime, gameplay, visual or performance acceptance is
claimed for this change. The prior 1.0.13 source, ZIP and installation backup
remain recoverable. All other combined functionality is retained.
