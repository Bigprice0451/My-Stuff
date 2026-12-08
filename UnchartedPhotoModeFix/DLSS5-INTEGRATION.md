# Optional DLSS 5 controls and U4 shadow recording

This is an experimental community neural-rendering integration. It is separate
from NVIDIA DLAA and the OptiScaler FSR path. It does not replace their DLLs or
alter either game's executable. The combined candidate remains based on 1.0.17.

## Installation and operation

The release keeps the optional backend inert under `UnchartedChloeAddon/DLSS5`
until `Install-DLSS5.ps1` is run once, with the games closed. That installer
checks every selected binary's SHA-256, chooses the RTX family automatically,
backs up previous files and updates only the optional runtime and its INI keys.
It establishes `RenoDX.DLSS5/NeuralUplift=0` BEFORE loading the backend on the next
launch. It preserves an existing explicit choice. Unrelated ReShade settings
and Photo Studio settings are retained. Default RenoDX hotkeys are disabled to
avoid taking Photo Studio's keys. `EnableHooks=2` selects NGX-only interception.

After installation, Photo Studio > Image quality exposes Enable DLSS 5,
Subtle/Balanced/Strong and the Custom window. All of these changes apply to the
already-loaded backend immediately; no game restart or Swapper application is
needed to change them. First activation can stall during model initialization.
Off bypasses neural evaluation; the backend's tracking hooks and cached
allocations remain loaded for live reactivation. A full backend uninstall is
therefore a different operation from toggling the effect off.

The three strengths are 0.35, 0.65 and 1.0 overall intensity, with structure,
global tone and local tone multipliers at 1.0. They are appearance strengths,
not advertised GPU precision/performance tiers. Custom includes all 14 editable
appearance/input controls exposed by the pinned callback, excluding the master
enable switch. Custom is stored separately in `PhotoStudio.DLSS5.Custom` within
ReShade.ini. Selecting another strength never overwrites it; restoring Custom
never implicitly enables rendering. Backend changes use its original save path.
The original RenoDX panel remains available for its real evaluation status.

## Adapter contract

`src/dlss5_backend.hpp` adapts the MIT-licensed UI bridge from
https://github.com/rakanki911/DLSS5-Swapper at commit
`24bd2aca7a7451ce94e564366381e33cac9dcdba`,
`overlay/renodx-ui-bridge.hpp`. Copyright 2026 Rakan Alkhaldi.
The complete license is `third_party/dlss5-swapper/LICENSE`.

This is NOT a public RenoDX API. Only the 1,732,608-byte v4.7 backend with SHA-256
`d5adf82eb44b065f4c590ac91fe824bab07afea0eb9f994bde936710c8593952`
is accepted. Its file hash, in-memory initialization/registration signatures,
and ReShade ImGui 1.92.5 table identity must all match before calling the panel.
Unknown versions fail closed; never merely update the hash for a new build.

During a synchronous original callback at RVA 0x2a600, only this module's private
ImGui table pointer at RVA 0x196ca0 is redirected to a stack-local copy. A guard
restores it before returning. The global ReShade table is untouched. Scalar
addresses exist only during the callback. Values, enum names and ranges come
from the real widgets; queued changes pass through the backend's own setters
and a second callback reads them back. No NR state is poked by offset. Hidden
widgets cannot respond to pointer input. All work occurs on the overlay thread
while this panel is drawn, not on the native game update thread.

Runtime files come from the matching `RankFTW/rhi-repo` release archives. Their
download and DLL hashes, sizes and parsed CUDA fatbin architectures are recorded
in `ExternalRuntime/DLSS5/manifest.json` at the workspace root. RTX20/30 uses
310.8.SF-v2 (sm75/86), RTX40 uses 310.8.0-RTX40 (sm89), RTX50 uses 310.8.0 (sm120).
This does not implement the guessed FP4/FP8/FP16-by-series mapping. The modified
community runtimes are not represented as valid NVIDIA-signed production code
or officially supported DLSS 5 on older GPUs. The MIT license covers the adapter,
not NVIDIA runtime files. No redistribution rights are inferred from that license.

## Shadow telemetry

`src/shadow_telemetry.hpp` exports `ChloeShadowTelemetry`:
64-byte header (magic CCHSHDW1, version 1), then 512 64-byte rows. Each row holds
sequence, device/handle identity, creation QPC, width/height/format, layers,
mips, samples and active state. Sequences bracket publication. Creation and
destruction maintain a bounded catalog; callbacks do no GPU readback and no
game-memory inspection. Destruction uses a small indexed map, not a 512-row
scan for every unrelated resource. The present callback only publishes flags
for hook readiness and the two live shadow switches.

The recorder samples at 1 Hz, rejects changing rows, and records overflow and
unavailable gaps. Separately, its SHA-pinned U4 reader inspects native descriptor
types 24..33, the engine ceiling and previous-pool chunk. Traversal has a 32-node
and 512-KiB read budget with owner/entry rechecks. Native descriptor dimensions
are requests, while the depth catalog is actual resource creation. Neither is
proof of character/self-shadow pixel attribution. The report can inspect both
at the selected video time, including new/replaced resources and observation age.

## Verification and limits

The hidden WARP D3D12 fixture exercises the shipping panel, the actual pinned
backend, immediate on/off, three strengths, Custom restore/persistence, invalid
values and hash rejection. It also observes real native depth-resource creation,
destruction and replacement. Its 50 checks passed over 10 callback frames / 12
presents. The RTX40 runtime loaded and its hash was acknowledged by RenoDX; no
neural evaluation or game was run. Recorder fixtures cover bounded reads, cycles,
ownership changes, changing rows, old recordings and timeline preservation.

No further in-game testing is authorized. Actual U4/LL NR image quality, driver
616.92 behavior, 1% lows and character/self-shadow improvements remain unverified.
Do not equate a successful control readback with successful neural rendering.
