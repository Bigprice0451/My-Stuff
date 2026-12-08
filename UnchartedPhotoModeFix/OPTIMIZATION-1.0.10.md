# Visual-preserving overhead review

This candidate starts from public 1.0.9. The user requested a broad review of
mod overhead, especially work that could affect 1% lows, with every existing
visual and camera behavior preserved. Gameplay testing remains with the user.
No game process was launched, controlled, profiled or benchmarked for this work.

## Changes

The history writer used to construct a temporary deque and lock the producer
queue every presentation frame, even with nothing to write. It now checks an
atomic pending flag first. Producers set that flag after enqueueing under the
queue mutex; the consumer clears it under the same mutex after swapping queues.
An event racing an idle check is retained for the next drain. Lost events still
wake the writer. Startup, failed-open retries, write recovery, event ordering,
overflow reporting and append-only files retain their existing behavior.
Active event writing remains synchronous; this change does not claim to remove
disk stalls during an actual diagnostic write.

Pose-status consumers previously evaluated every body/finger marker merely to
obtain an edit token. `Runtime::editor_status()` now exposes the existing small
status snapshot under the same body lock and frozen/session/selection checks.
The hand panel/workflow and pose bridge use it. A hidden pose editor also uses
it for Undo eligibility; full geometry is calculated after the visibility gate.
Visible handles keep the same geometry path, and edits keep their native
consumer, owner, revision and lifetime checks. No pose math or render output
has been approximated, throttled or cached across actor lifetimes.

Both 1.0.9 and this candidate made zero heap allocations in the idle-history
fixture with the tested LLVM-MinGW toolchain. The improvement there is avoiding
the empty-queue lock and container handling, not reducing measured allocations.

## Sari gate and Photo entry follow-up

The action-camera selection now returns a callback-local rejection bit when the
sari gate refuses customization. Focus, target and eye fallback no longer walk
the same current-player handle a second time after that rejection. The original
native callback still runs. Its outputs are unmodified in the sari case. This
bit stores no pointer, never survives a callback, and is recomputed for every
new camera query. Actor generation/type checks, settings, interpolation and
collision math are unchanged. The isolated camera fixture counts exactly one
gate call per rejected callback and compares its output to the native vectors.

A fresh Space press used to be consumed when the native cinematic singleton
was briefly unpublished. The existing scene reader explicitly distinguishes
this unknown state from gameplay. The shortcut now retries that same held
press for less than 100 ms, only while the reader returns unknown. Release,
focus generation, overlay/native menu, a changed action, known gameplay, or
the deadline cancels it. A confirmed cinematic still goes through the original
native eligibility check, and the actual entry request expires with its update.
There is no input queue, timer thread, retained scene pointer or automatic
retry after native entry refusal. Idle held/released keys do not poll the scene.

Rewind and playback now share one post-update Space sample, preventing a key
transition between those two handlers from giving them conflicting observations.
F6 remains entirely native: the mod's input detour still calls and preserves
the original query. No button, controller mapping, menu rule, pause ownership,
entry/exit barrier, or native availability gate has been changed. Offline tests
verify those contracts; whether this resolves the reported feel in the game
has not been established.

## Review scope and intentionally retained work

| Area reviewed | Result |
| --- | --- |
| ReShade presentation and overlay callbacks | Removed empty history work and hidden/status-only marker evaluation. Startup work and explicitly requested diagnostics remain. |
| Action/aiming cameras and sari gate | Removed duplicate rejected-outfit checks within action-camera callbacks. Camera profiles, interpolation, collision, recentering and outfit rules remain unchanged; no identity result is reused across callbacks. |
| Body/face consumers, playback and exit barriers | Lifetime, scene, owner and native-consumer barriers are correctness requirements. They were retained. Hand integration uses the existing transaction path. |
| Hair/cloth/accessory callbacks and GPU submissions | Existing idle fast paths and ownership checks were retained. No simulation, shape or update-rate changes. |
| Equipment visibility | Existing bounded inventory reads and live generation checks retained; the accepted equipment binary is reused unchanged. |
| Performance and shader telemetry | Recorder-requested binding counters remain dormant while idle. Shader provenance capture and recorder compatibility remain available. |
| Image quality, shadows, DLSS, TAA, ultrawide and previews | No settings, resolution, quality, shader, asset or rendering changes. ReShade, DLSS and every existing preview are reused unchanged. |

## Reproduction and limits

From the release root, run `Test-HandsOptimization.ps1` with an installed
LLVM-MinGW compiler, `-GameImage` pointing to the supported local `tll.exe`, and
`-Evidence` pointing to a new directory. The executable is read as fixture data;
it is never launched. Optional `-BaselineSource` points to 1.0.9's Photo Studio
`src` directory and compiles the identical idle-work fixture against that source.
All fixture inputs needed for the native body C++ test are included under
`tests/fixtures`, with their provenance and hash. These inputs are not packaged
with the player download.

The idle-work fixture counts actual heap allocations across 20,000 empty drains
and compares the full/status snapshot CPU paths. Those timings are isolated
microbenchmarks and depend on machine load; they are not game FPS or 1% lows.
History tests exercise concurrent enqueue/drain, overflow and failure wakeup.
Hand, body, editor, camera and ReShade ABI fixtures cover affected behavior.
`verify_release_scope.py` verifies unchanged camera math/render/catalog source and
runtime dependencies. Neither source parity nor fixtures establish visual
acceptance in the game. No improved frame-rate claim is made.
