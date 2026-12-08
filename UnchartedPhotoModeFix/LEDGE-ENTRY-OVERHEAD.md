# Ledge camera entry overhead — September 20, 2026

The user re-reported a repeatable 1% low drop on ledge grabs/climbs after 1.0.6.
The old D5AC repair removed VirtualQuery from target/eye candidate evaluation,
but left it on settings reads and activation. Native activation calls the reader
with camera + 0x5C0, producing three synchronous queries of the same live heap.
Prior game measurements found large-region queries around 0.4–0.5 ms; that is
historical evidence, not a measurement of this user's current hitch.

The guarded callbacks already own the live camera and their original functions
have read/written it. They now check current toggles, exact vtable/settings and
constraints directly, as target/eye/focus already do. A settings destination
equal to the native camera's embedded prefix uses that ownership; unfamiliar
destinations still require a committed writable mapping. Installation guards
remain. No pointer is cached across callbacks and no validation is deferred.

No camera geometry, hip-follow strength, settling rate, collision, search count,
input range, panning, shadow quality or player setting changes. The optional
settling hook remains independent of the seven base camera hooks.

action_camera_tests.cpp requires zero memory-map calls for every native-owned
activation, including unrelated/disabled/restricted cameras, and reloads. It
separately requires the mapping guard for unfamiliar settings destinations.
The actual MinHook/assembly fixture remains required at 30/60/120/144 FPS.

This removes a specific source of camera-entry overhead. It does not establish
that all climb hitching is fixed or quantify 1% low improvement. No gameplay
recording was started: the user explicitly declined recorder tests. Current
build, installation and acceptance belong in Verification/Ledge-Entry-Overhead-20260920.
Published release 1.0.6 and its exact source seal remain unchanged until promotion.
