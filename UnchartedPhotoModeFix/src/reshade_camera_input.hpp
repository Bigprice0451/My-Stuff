#pragma once
#include "pose_editor_camera_input.hpp"
#include "reshade_imgui_abi.hpp"

namespace pose_editor_camera
{
// Shared by editor markers and the optional menu-open camera route. Only
// copied intent crosses to the native camera callback; widgets retain input.
template<class Host>void sample_controls(Input &input,Host &host,bool overlay_open,
                                        bool pan_enabled=true,bool require_right_button=true)
{
    if(!input.allowed)return;
    input.forward=float(host.is_key_down('W'))-float(host.is_key_down('S'));
    input.strafe=float(host.is_key_down('D'))-float(host.is_key_down('A'));
    input.vertical=float(host.is_key_down('E'))-float(host.is_key_down('Q'));
    input.boost=host.is_key_down(VK_SHIFT);
    if(pan_enabled&&ImGui::IsMouseDown(ImGuiMouseButton_Middle))input.motion=Motion::pan;
    else if(!require_right_button||ImGui::IsMouseDown(ImGuiMouseButton_Right))
        input.motion=overlay_open?Motion::look:Motion::raw_look;
    if(input.motion==Motion::look||input.motion==Motion::pan)
    {input.x=ImGui::GetIO().MouseDelta.x;input.y=ImGui::GetIO().MouseDelta.y;}
}
}
