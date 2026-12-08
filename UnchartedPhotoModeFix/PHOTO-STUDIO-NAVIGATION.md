# Photo Studio section order (1.0.12)

The default is Camera, Character, Position, Poses, Pose editor, Expressions,
Photo Mode, Image quality. Camera is selected initially. The existing top
dropdown supports dragging its rows to another row's position. The row list
updates on drop; tabs keep their committed order until the dropdown closes.
Clicking a row selects that section. Escape, clicking outside, closing ReShade
with Home, collapsing Photo Studio or changing ReShade pages also commits a
completed drop. Reset to default order restores the default and closes the menu.
Neither reordering nor resetting changes the selected section. Tabs cannot drag.

`src/photo_studio_sections.hpp` owns stable section identities, strict parsing,
the draft/committed order and a render-frame heartbeat. The UI adapter in
`src/photo_studio_navigation_ui.hpp` uses public ImGui APIs only. The stable
permutation keys the tab bar because ImGui caches tab ordering. Controls keep
their existing underlying state; only navigation is changed. No engine-thread
work, camera math, pose data, shaders or input bindings are changed.

The ReShade render callbacks exclusively own the navigation state. The present
callback commits if the panel stops drawing; it never invokes ImGui. The
heartbeat allows the current draw to finish before treating the panel as hidden.
`dllmain.cpp` reads `[PhotoStudio] SectionOrder` from the existing addon INI once
and writes only after a changed menu closes. Values are comma-separated stable
keys, not translated labels. Missing, duplicated, extra or unknown keys fall
back to the default. A failed save leaves the session order usable, reports the
failure in the panel/log, and never overwrites unrelated INI sections.

## Reproduce verification

Run `python -B UnchartedPhotoModeFix/tests/run_photo_studio_navigation_tests.py`
from the release workspace with LLVM-MinGW on PATH. The runner downloads eight
test-only ImGui source files at the production header's pinned revision into
`build/navigation_imgui`, checking their recorded SHA-256 values every time.
Production has no new dependency. The headless test submits real ImGui mouse
and keyboard events without OS input, checks tab geometry, drag/drop, normal
selection, close paths, reset, and an actual Windows INI save/reload. Upstream
test hooks are compiled only into this executable, never the addon.

`Test-Package.ps1` also checks the real ReShade ABI in the isolated hidden D3D12
host. These checks do not claim in-game visual acceptance or measured 1% lows.
