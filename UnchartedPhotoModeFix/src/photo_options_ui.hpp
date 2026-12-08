#pragma once
#include "native_photo_options.hpp"
#include "native_photo_frames.hpp"

namespace photo_options_ui
{
inline void draw(native_photo_options::Runtime &runtime,native_photo_frames::Runtime &frames,bool (*save_frames)(bool),bool overall_ultrawide=false)
{
    using namespace native_photo_options;
    const auto state=runtime.snapshot();
    if(!state.available)ImGui::TextWrapped("Enter Photo Mode with F6 to adjust the shot.");
    ImGui::BeginDisabled(!state.available);
    const auto reset=[&](Field field)
    {
        ImGui::SameLine();ImGui::PushID(static_cast<int>(index(field)));
        if(ImGui::SmallButton("Reset"))runtime.request_reset(field,state.epoch);
        if(ImGui::IsItemHovered())ImGui::SetTooltip("Restore this setting's Photo Mode default.");
        ImGui::PopID();
    };
    const auto slider=[&](Field field,const char *label,const char *format="%.0f%%")
    {
        const auto i=index(field);auto value=state.values[i];
        ImGui::TextUnformatted(label);reset(field);ImGui::SetNextItemWidth(-1);
        ImGui::PushID(static_cast<int>(i));
        if(ImGui::SliderFloat("##value",&value,state.minimum[i],state.maximum[i],format))runtime.request(field,value,state.epoch);
        ImGui::PopID();
    };
    const auto checkbox=[&](Field field,const char *label)
    {
        bool value=state.values[index(field)]!=0;
        if(ImGui::Checkbox(label,&value))runtime.request(field,value?1.0f:0.0f,state.epoch);
        reset(field);
    };
    const auto choices=[&](Field field,const char *label,const auto &names,unsigned size)
    {
        const auto current=static_cast<unsigned>(state.values[index(field)]);
        ImGui::TextUnformatted(label);reset(field);ImGui::SetNextItemWidth(-1);
        ImGui::PushID(static_cast<int>(index(field)));
        if(ImGui::BeginCombo("##choice",current<size?names[current]:"Unavailable"))
        {
            for(unsigned i=0;i<size;++i)
            {
                if(ImGui::Selectable(names[i],current==i))runtime.request(field,float(i),state.epoch);
                if(current==i)ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    };
    if(ImGui::CollapsingHeader("Camera and depth of field",ImGuiTreeNodeFlags_DefaultOpen))
    {
        slider(Field::fov,"Field of view","%.1f degrees");
        slider(Field::roll,"Camera roll","%.1f degrees");
        checkbox(Field::dof,"Enable depth of field");
        ImGui::BeginDisabled(state.values[index(Field::dof)]==0);
        slider(Field::distance,"Focus distance","%.1f m");
        slider(Field::blur,"Blur strength");
        ImGui::EndDisabled();
        ImGui::TextWrapped("Focus distance sets what stays sharp. Blur strength controls how soft the foreground and background become.");
    }
    if(ImGui::CollapsingHeader("People in the shot",ImGuiTreeNodeFlags_DefaultOpen))
    {
        constexpr const char *names[]={"Show everyone","Hide Chloe","Hide companions","Hide enemies","Hide civilians","Hide everyone","Hide all NPCs (keep Chloe)"};
        choices(Field::hide,"Character visibility",names,static_cast<unsigned>(state.maximum[index(Field::hide)])+1);
        ImGui::TextWrapped("Visibility changes last for this Photo Mode session. Equipment controls are in Character.");
    }
    if(ImGui::CollapsingHeader("Colour and image effects"))
    {
        std::array<const char *,64> names{};
        for(unsigned i=0;i<state.filters;++i)names[i]=state.filter_names[i].data();
        choices(Field::filter,"Colour filter",names,state.filters);
        slider(Field::filter_strength,"Filter strength");
        slider(Field::exposure,"Brightness");slider(Field::saturation,"Saturation");
        slider(Field::sharpness,"Sharpness");slider(Field::chromatic,"Chromatic aberration");
        slider(Field::grain,"Film grain");slider(Field::motion_blur,"Motion blur");
    }
    if(ImGui::CollapsingHeader("Frame, vignette and logo"))
    {
        std::array<const char *,64> names{};
        for(unsigned i=0;i<state.frames;++i)names[i]=state.frame_names[i].data();
        choices(Field::frame,"Frame",names,state.frames);
        ImGui::BeginDisabled(!frames.installed()||overall_ultrawide);
        bool fit=frames.enabled();static bool save_failed=false;
        bool changed=ImGui::Checkbox("Fit frames to ultrawide",&fit);
        ImGui::SameLine();
        if(ImGui::SmallButton("Reset##ultrawide")){fit=false;changed=true;}
        if(changed){frames.set(fit);save_failed=!save_frames(fit);}
        ImGui::EndDisabled();
        if(overall_ultrawide)ImGui::TextWrapped("Enabled automatically by the overall ultrawide fix. Turn that off to choose frame fitting separately.");
        ImGui::TextWrapped("Fits the frame to the full width while keeping decorations in proportion. Saved preference; off by default.");
        if(!frames.installed())ImGui::TextWrapped("Frame fitting is unavailable for this game build.");
        if(save_failed)ImGui::TextWrapped("The preference could not be saved. It still applies for this session.");
        constexpr const char *logos[]={"Off","Top left","Top right","Bottom left","Bottom right"};
        choices(Field::logo,"Game logo",logos,5);
        checkbox(Field::vignette,"Enable vignette");
        ImGui::BeginDisabled(state.values[index(Field::vignette)]==0);
        slider(Field::vignette_size,"Vignette size");slider(Field::vignette_strength,"Vignette strength");
        ImGui::EndDisabled();
    }
    ImGui::Separator();
    if(ImGui::Button("Restore settings from Photo Mode entry"))runtime.request_reset(state.epoch);
    ImGui::EndDisabled();
    if(state.write_blocked)ImGui::TextWrapped("The scene changed before the adjustment could be applied. Try again in Photo Mode.");
}
}
