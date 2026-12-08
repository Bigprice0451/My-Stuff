#pragma once
#include "body_pose_runtime.hpp"
#include "reshade_imgui_abi.hpp"
#include "hand_pose_workflow.hpp"

namespace hand_poses
{
// UI intent only. Frozen-frame capture and pose publication stay on Runtime's
// existing native interpreter path; no file or game pointer is retained here.
class Panel
{
public:
    void cancel(body_pose::Runtime &runtime){workflow_.cancel(runtime);}
    void tick(body_pose::Runtime &runtime){workflow_.tick(runtime,GetTickCount64());}
    void draw(body_pose::Runtime &runtime)
    {
        const auto body=runtime.snapshot();const auto editor=runtime.editor_status();
        ImGui::TextWrapped("Apply a hand shape to the left hand, right hand, or both. Arms, body and expression stay as they are.");
        if(!body.frozen)ImGui::TextWrapped("Enter Photo Mode and pause to use hand poses.");
        int selected=static_cast<int>(side_);
        for(unsigned i=0;i<3;++i)
        {
            if(i)ImGui::SameLine();
            if(ImGui::RadioButton(i==0?"Left hand":i==1?"Right hand":"Both hands",selected==static_cast<int>(i)))side_=static_cast<Side>(i);
        }
        ImGui::BeginDisabled(!body.installed||!body.frozen||editor.dragging||workflow_.busy());
        ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##hand_shape",presets[preset_].label,ImGuiComboFlags_HeightLarge))
        {
            for(std::size_t i=0;i<presets.size();++i)
                if(ImGui::Selectable(presets[i].label,preset_==i))preset_=i;
            ImGui::EndCombo();
        }
        if(ImGui::Button("Apply hand pose"))workflow_.start(runtime,side_,preset_,GetTickCount64());
        ImGui::BeginDisabled(!editor.available);
        for(unsigned hand=0;hand<2;++hand)
        {
            bool locked=runtime.editor_status().hand_locked[hand];
            if(ImGui::Checkbox(hand==0?"Lock left hand shape":"Lock right hand shape",&locked))
                runtime.set_hand_pose_lock(runtime.editor_status().token(),hand,locked);
        }
        if(ImGui::Button("Reset selected hands"))
            workflow_.reset(runtime,side_,preset_);
        if(ImGui::Button("Undo"))runtime.undo_editor(runtime.editor_status().token());
        ImGui::EndDisabled();ImGui::EndDisabled();
        ImGui::TextWrapped("Lock a hand shape to keep it when changing body poses. The wrist follows the body; locked fingers stay unchanged. Unlock to change that hand. Locks clear on playback or Photo Mode exit. Save the finished pose in Pose editor to keep it.");
        if(!workflow_.status().empty())ImGui::TextWrapped("%s",workflow_.status().c_str());
    }
private:
    Workflow workflow_;
    Side side_=Side::both;
    std::size_t preset_=0;
};
}
