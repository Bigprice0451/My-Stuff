# Camera presentation stalls

The 2026-09-20 ledge-drop capture isolated 4-10 ms stalls inside
`on_reshade_present`, on the one-second phase of an obsolete camera-entry
logger. All six frames exceeding 16.67 ms overlapped its long callbacks.
Camera starts themselves took at most 0.0168 ms in the instrumented personal
build. Evidence is under staging `Verification/Ledge-Drop-20260920`.

Remove routine activation logging from the presentation callback. ReShade
6.8 opens its log with `FILE_FLAG_WRITE_THROUGH` and writes synchronously:
https://github.com/crosire/reshade/blob/v6.8.0/source/dll_log.cpp
A once-per-second limit does not prevent a disk stall on that frame.
The old limit of 64 messages also made the overhead depend on session age.

Camera geometry, settling, settings, native guards and startup diagnostics
are unchanged. Use the instrumented personal build's request-only memory
telemetry for investigations; do not add routine render-thread log writes.

Two repeated user recordings of the installed personal counterpart showed no
recurrence of the 4-10 ms stalls before unrelated late-recording interference.
Matched seconds 1-40 improved from 94.99 FPS 1% lows to 114.92/114.49 FPS;
worst frames improved from 18.83 ms to 8.90/9.15 ms. The runs contain different
numbers of manually triggered camera starts. See the verification README for
full evidence and limitations. This public build remains an unpublished release
candidate. The approved 1.0.6 archive and historical source are unchanged.
