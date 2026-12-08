# Highest quality Chloe model

## Control and scope

Home > Photo Studio > Image quality > **Highest quality Chloe model** is an
independent, opt-in checkbox. `[ImageQuality] HighestQualityChloe=1` in
`UnchartedPhotoModeFix.ini` keeps the selection across launches. Missing/zero
means automatic native detail. Toggling it affects subsequent render frames;
Photo Mode, freezing and the overlay being open are not requirements.

The native Chloe body and head already contain four geometry levels. The live
cutscene inspected on September 10 used those same multipart assets, not a
separate replacement cinematic skeleton. This option extends the best geometry
through the intermediate viewing ranges. It retains the furthest native level
and the independent native shadow/material ranges. It does not replace hair,
clothing textures, shaders, rigs, NPCs, or any actor archive.

This can cost additional GPU work when Chloe would otherwise use intermediate
geometry. Disable it to restore automatic detail. No changes accumulate in
model assets or saved poses.

## Native adapter

`src/chloe_model_detail.hpp` owns the hook and request state. The UI/configuration
integration is in `src/dllmain.cpp`. One atomic bool communicates the request
to native render workers. The callback runs on the game's own frame-building
path, while that path owns its render instances. It never injects an engine call
from an external thread. It does not retain entity pointers across frames.

Supported `tll.exe` SHA-256:
`D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A`.
Addresses below are image-relative, not fixed process addresses. Startup checks
the executable and the copy routine's entry, caller and field-copy instructions.
An unsupported layout or failed installation disables the control with a log
message. The module is pinned before enabling its callback.

| Native location | Role |
| --- | --- |
| `0x1930990` | Five-argument render-instance to per-frame record copy |
| Return `0x181B68F` | Main foreground frame builder; other callers bypassed |
| `0x3EEBE80` | Current player handle and generation |
| `0x2A4BFE8` | Expected player type vtable |
| Player `+0x170` | Chloe type ID `0x3F334972` |
| Player `+0x198` | Visual controller |
| Visual `+8`, `+0x14` | Group pointer and count |
| Group stride `0x250`, `+0x242` | Geometry group and level count |
| LOD slot stride `0x20` | Instance pointer, resource pointer |
| Instance `+0x250` | Owning player generation |
| Instance `+0x110`, `+0x114`, `+0x118` | Level index, geometry range start/end |
| Instance `+0x120`, `+0x124` | Separate shadow/material ranges; not changed |

The original copy always executes once with all five arguments. Only afterwards
does the adapter validate Chloe's generation, vtable, type and exact membership
in her visual groups. Counts are bounded, resources must exist, ranges must be
finite and ordered, and the destination must match the source's original range.
The geometry producer is `0x1751E30`; `0x17526A4` onward builds the native adjacent
ranges from the resources. The renderer copies them at `0x1930A51` onward.

For the inspected four-level body/head, original ranges are `[0,1]`, `[1,4]`,
`[4,15]`, `[15,0]`. The last zero is the native unlimited-end sentinel.
Enabled copies use `[0,15]`, `[15,15]`, `[15,15]`, `[15,0]`, excluding intermediate
geometry ranges and retaining the final fallback. The only adapter writes are
eight bytes at per-frame detail `+0x14/+0x18`. Source instances, material ranges,
fade values, visibility, transforms and render resources remain native.
Disabling simply stops those writes, so the next copy restores automatic ranges.

The callback does not allocate, log, call `VirtualQuery`, use a mutex, scan an
actor registry, or read configuration from disk. Non-player generations exit
before visual-group inspection. The optional diagnostic counter counts adjusted
records, not rendered triangles or measured image quality.

## Evidence and acceptance

Build C30A SHA-256:
`C30A7FFF5F4CBEF916B9A91A3034D83A5F8BBC4AEB1ED2EBE64B27676B2FEDCB`.

`Verification/chloe-high-detail-20260910` contains read-only cutscene/player and
visual-group captures, and the relevant native producer/copy disassembly.
These establish ownership and field layout; they do not prove GPU selection or
visual improvement. No memory writes were used to capture that evidence.

Focused native-shaped fixture checks passed: 20,724 normal assertions plus
signature/create/enable failures. They cover the five-argument ABI, exact caller
restriction, disabled behavior, repeated toggles, unrelated fields, stale or
different owners, missing resources, malformed counts and nonfinite ranges.
The fixture substitutes the original copy; this is adapter verification, not
execution of the game's complete renderer. Existing action-camera checks also
passed (8,535 normal assertions and failure scenarios). The addon compiled with
the existing HDR shaders and idle performance-recorder support.

Runtime and visual acceptance must be recorded separately after installation:

1. Enable the checkbox during normal gameplay; check Chloe's body/head at an
   intermediate viewing distance and compare with the option off.
2. Repeat during a cutscene and Photo Mode; check for missing/overlapping
   geometry, facial shading or shadow problems, including a distant camera.
3. Toggle off and on repeatedly; check recovery and frame rate while moving,
   grabbing/climbing ledges and aiming. Camera behavior should remain unchanged.
4. Leave enabled, restart normally, and check the saved selection. Turn off and
   restart to check that the disabled choice also persists.

At source-seal creation, runtime/visual acceptance is pending. Later receipts
belong beside the evidence; never edit an immutable source seal to imply that
earlier validation had already occurred.

## Build and recovery

Run `tests/run_chloe_model_detail_tests.ps1 -Compiler <compiler>` with the
supported game executable as its hash-checked fixture. The normal `build.ps1`
includes this suite; `-CompileOnly` only builds, so retain focused test logs
separately. `CHLOE-MODEL-DETAIL.md`, the source, tests and compiler map are sealed
with the addon and dependencies using `seal_release.py`.

Install only through `Install-SealedAddon.ps1` with the previous 6606 receipt
and exact hashes. It refuses a running game, backs up the old addon, verifies
the seal and protected files, then replaces the addon atomically. This feature
needs no actor-bundle switch and no HDR/driver or companion-addon changes.
For rollback, close the game and restore the previous addon from the installation
backup using the recorded hashes. Disabling the checkbox is sufficient for
ordinary recovery from an unwanted quality/performance tradeoff.
