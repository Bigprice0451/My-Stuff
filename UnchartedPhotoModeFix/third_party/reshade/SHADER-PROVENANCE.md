# ReShade GUI shader fixtures

The two unmodified files in `res/shaders` were copied from the local original
ReShade 6.8.0 source tree at
`D:\Uncharted Legacy Mod Staging\reshade-6.8.0-source`.
Upstream: https://github.com/crosire/reshade/tree/v6.8.0/res/shaders

They are test fixtures, not replacement game shaders. The HDR test compiles
the original pixel shader and checks actual GPU output against known luminance.
The original BSD-3-Clause terms are retained in `LICENSE.md`.

SHA-256 pins:

- `imgui_ps_4_0.hlsl`: `805C580DA0509571453BFCF6BC69E6434FABAC8BC4F7B2C4639A87FBCE43DB15`
- `imgui_hdr.hlsl`: `0A67303CA1B6A05BB312E03514088AE986C2F907E4E9379FAD7003D0864E4045`

If the installed ReShade GUI pipeline changes, review its tint/texture
composition before updating these fixtures and the production color conversion.
