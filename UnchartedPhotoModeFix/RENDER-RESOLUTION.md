# Shared DLSS / FSR rendering resolution

The Image quality controls use one input-size policy for NVIDIA DLSS/DLAA,
automatic FSR 4/3.1 and explicit FSR 3.1. Native is 100%, Quality 67%, Balanced
58%, Performance 50%; Custom accepts an integer 1–100%. These are percentages
of each output dimension, not pixel count. Subnative dimensions are rounded to
the nearest even pixel and never exceed output dimensions. Native preserves
the exact output dimensions. Existing installations default to Native 100%.

`render_scale.hpp` owns the policy; `render_scale_settings.hpp` owns persistence.
`ImageQuality/RenderScalePreset` is 0..4 and `CustomRenderPercent` is 1..100.
Custom is retained while another preset is selected. Invalid saved values are
clamped. Existing unrelated INI fields are preserved. The legacy `DLAA` key
still enables the managed-size override, and F7 still toggles that override.
Internal `native` boolean/ticket names are retained for ABI compatibility; they
now mean the selected managed scale, which defaults to 100%.

The guarded NGX optimal-settings hook reads target Width/Height, calculates both
input dimensions once on OutWidth, then latches them for OutHeight and dynamic
bounds. Never resize an already-created input resource or substitute creation
dimensions after allocation. A scale edit queues the existing renderer-owned
refresh; successful feature creation must report exactly the requested input
size before the request is acknowledged. An edit during an older query can
invalidate that older request but cannot mix width and height. The newer ticket
remains pending until the renderer consumes it. Disabling the override forwards
the game's normal quality choice. Very small custom sizes can be refused by a
backend; the UI reports that failure and another scale can be selected.

The UI shows selected input/output dimensions and saves changes. Percentage
changes apply live. Switching the backend itself still requires the existing
one-time restart. No change is made to optional DLSS5 neural-rendering strength
or its saved customization; that is separate from DLSS Super Resolution.

Offline tests: `tests/render_scale_settings_tests.cpp` exercises actual INI
round trips, defaults, bounds and query latching. `tests/run_dlaa_tests.ps1`
executes the native refresh detour and NGX-wrapper fixtures for U4 and Lost
Legacy, including cold/late install, initial query races, partial-hook failures,
all presets, custom values, restoring 100%, K hints and acknowledgements.
These prove dimension/lifecycle contracts, not live DLSS/FSR image quality.
