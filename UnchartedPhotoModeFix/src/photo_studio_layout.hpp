#pragma once
#include "reshade_imgui_abi.hpp"

namespace photo_studio_layout
{
struct PanelBounds {ImVec2 position,size;int frame;};
inline PanelBounds observe()
{
    // ReShade begins this registered window before our callback. Moving or
    // resizing it here invalidates that frame's established content/clip rects.
    // Observe only; the user and ImGui own window geometry and font scaling.
    // ReShade exposes docking through the shared ImGui context, so this applies
    // to its panels: ordinary dragging moves; Shift+drag deliberately docks.
    ImGui::GetIO().ConfigDockingWithShift=true;
    return {reshade_imgui_abi::window_position(),reshade_imgui_abi::window_size(),ImGui::GetFrameCount()};
}
}
