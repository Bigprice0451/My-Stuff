#pragma once
#include "expression_pose_runtime.hpp"
#include "tongue_preset.hpp"
#include "pose_editor_undo_shortcut.hpp"
#include "reshade_imgui_abi.hpp"
#include <vector>

namespace tongue
{
class Panel
{
public:
    void initialize(std::filesystem::path directory){directory_=std::move(directory);reload();}
    bool cursor_mode()const{return visible_.load(std::memory_order_acquire);}
    bool pointer_owned()const{return pointer_.load(std::memory_order_acquire);}
    bool owns_undo()const{return owns_undo_;}
    void launcher(bool available)
    {
        ImGui::Separator();ImGui::BeginDisabled(!available);
        if(ImGui::Button("Tongue controls"))open_=true;
        ImGui::EndDisabled();
    }
    bool draw(expression_pose::Runtime &runtime,bool foreground,std::uint64_t focus,reshade::api::effect_runtime &host)
    {
        pointer_.store(false,std::memory_order_release);visible_.store(false,std::memory_order_release);owns_undo_=false;
        const auto state=runtime.snapshot();
        if(epoch_!=state.epoch||selection_!=state.selected||saved_!=state.native_saved_id)
        {history_.clear();gesture_=false;epoch_=state.epoch;selection_=state.selected;saved_=state.native_saved_id;}
        if(!open_||!foreground||!state.frozen)
        {
            shortcut_.update(host.is_key_down(VK_CONTROL),host.is_key_down('Z'),false,false,focus);
            runtime.end_tongue_edit();finish(runtime.tongue_snapshot().controls);return false;
        }
        visible_.store(true,std::memory_order_release);
        auto values=runtime.tongue_snapshot().controls;const auto before=values;
        bool changed=false,editing=false,undo_requested=false;
        ImGui::SetNextWindowSize(ImVec2(390,510),ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(30,100),ImGuiCond_FirstUseEver);
        const bool drawn=ImGui::Begin("Tongue controls###ChloeTongue",&open_,ImGuiWindowFlags_NoCollapse);
        owns_undo_=ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        pointer_.store(ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows)||ImGui::IsAnyItemActive(),std::memory_order_release);
        ImGui::GetIO().MouseDrawCursor=true;
        if(drawn)
        {
            ImGui::TextWrapped("Five controls, from the back of the tongue to its tip. Her mouth keeps the current expression while you edit.");
            ImGui::TextUnformatted("Extend tongue outward (millimetres)");
            ImGui::SetNextItemWidth(-1);
            changed=ImGui::SliderFloat("##tongue_extension",&values.extension_mm,0,50,"%.1f mm")||changed;
            editing=ImGui::IsItemActive()||editing;
            changed=ImGui::InputFloat("Millimetres",&values.extension_mm,0,0,"%.2f")||changed;
            editing=ImGui::IsItemActive()||editing;
            ImGui::SameLine();if(ImGui::SmallButton("Reset extension")){values.extension_mm=0;changed=true;}
            ImGui::Separator();
            ImGui::SetNextItemWidth(-1);
            if(ImGui::BeginCombo("##tongue_bone",labels_[bone_]))
            {for(unsigned i=0;i<5;++i)if(ImGui::Selectable(labels_[i],bone_==i))bone_=i;ImGui::EndCombo();}
            ImGui::Checkbox("Limit this tongue bone",&limits_[bone_]);
            for(unsigned axis:std::array<unsigned,3>{0,2,1})
            {
                ImGui::PushID(static_cast<int>(axis));
                const float minimum=limits_[bone_]?rig::bones[bone_].limits[axis][0]:-180.f;
                const float maximum=limits_[bone_]?rig::bones[bone_].limits[axis][1]:180.f;
                if(limits_[bone_])ImGui::Text("%s | %.0f to %.0f degrees",axes_[axis],minimum,maximum);
                else ImGui::Text("%s | limits off",axes_[axis]);
                ImGui::SetNextItemWidth(-1);
                changed=ImGui::SliderFloat("##angle",&values.angles[bone_][axis],minimum,maximum,"%.2f degrees",limits_[bone_]?ImGuiSliderFlags_AlwaysClamp:0)||changed;
                editing=ImGui::IsItemActive()||editing;
                ImGui::SetNextItemWidth(reshade_imgui_abi::content_region_available().x*.62f);
                const bool typed=ImGui::InputFloat("Degrees",&values.angles[bone_][axis],0,0,"%.2f");
                if(typed&&limits_[bone_])values.angles[bone_][axis]=std::clamp(values.angles[bone_][axis],minimum,maximum);
                changed=typed||changed;editing=ImGui::IsItemActive()||editing;
                ImGui::SameLine();if(ImGui::SmallButton("Reset")){values.angles[bone_][axis]=0;changed=true;}
                ImGui::PopID();
            }
            if(ImGui::Button("Reset this bone")){values.angles[bone_]={};changed=true;}
            ImGui::SameLine();if(ImGui::Button("Reset tongue")){values={};changed=true;}
            ImGui::BeginDisabled(history_.empty()||gesture_);
            undo_requested=ImGui::Button("Undo tongue edit (Ctrl+Z)");ImGui::EndDisabled();
            const bool allowed=owns_undo_&&!history_.empty()&&!gesture_&&!ImGui::GetIO().WantTextInput&&!ImGui::IsAnyItemActive();
            undo_requested=shortcut_.update(host.is_key_down(VK_CONTROL),host.is_key_down('Z'),host.is_key_down(VK_SHIFT)||host.is_key_down(VK_MENU),allowed,focus)||undo_requested;
            ImGui::Separator();ImGui::InputText("Preset name",name_,sizeof(name_));
            ImGui::BeginDisabled(editing||gesture_);
            if(ImGui::Button("Save tongue pose"))
            {
                std::filesystem::path output;
                const auto result=save(directory_,Preset{name_,values.angles,values.extension_mm},output);
                message_=result?"Tongue pose saved.":result.message;
                if(result)reload();
            }
            ImGui::EndDisabled();
            ImGui::SetNextItemWidth(-1);
            if(ImGui::BeginCombo("##saved_tongue","Choose a saved tongue pose"))
            {for(std::size_t i=0;i<presets_.size();++i){ImGui::PushID(static_cast<int>(i));if(ImGui::Selectable(presets_[i].name.c_str())){values={presets_[i].angles,presets_[i].extension_mm};changed=true;}ImGui::PopID();}ImGui::EndCombo();}
            if(ImGui::Button("Reload presets"))reload();ImGui::SameLine();
            if(ImGui::Button("Open preset folder")&&!directory_.empty())ShellExecuteW(nullptr,L"open",directory_.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            if(!message_.empty())ImGui::TextWrapped("%s",message_.c_str());
            ImGui::TextWrapped("The game has three tongue bones, so fine curls are approximated. Tongue presets leave the mouth and the rest of the expression unchanged.");
        }
        ImGui::End();
        editing=editing&&open_;
        if(undo_requested&&!history_.empty())
        {
            if(runtime.edit_tongue(history_.back(),epoch_,false))history_.pop_back();
            runtime.end_tongue_edit();return pointer_owned();
        }
        if(changed&&!gesture_){gesture_=true;start_=before;}
        if(changed||editing)
        {
            if(!runtime.edit_tongue(values,epoch_,editing))
                message_="The controls are outside their supported range, or the frozen face changed. The edit was not applied.";
            else message_.clear();
        }
        if(!editing){runtime.end_tongue_edit();finish(runtime.tongue_snapshot().controls);}
        return pointer_owned();
    }
private:
    void finish(const Controls &current)
    {
        if(gesture_&&current!=start_)
        {if(history_.size()==120)history_.erase(history_.begin());history_.push_back(start_);}
        gesture_=false;
    }
    void reload()
    {
        presets_.clear();if(directory_.empty())return;
        std::error_code error;if(!std::filesystem::exists(directory_,error))return;
        unsigned inspected=0;
        for(std::filesystem::directory_iterator it(directory_,error),end;!error&&it!=end;it.increment(error))
        {
            if(++inspected>1024){message_="Only the first 1024 tongue folders were read.";break;}
            const auto name=it->path().filename().wstring();
            if(!name.starts_with(L"Tongue-")||name.ends_with(L".pending")||!it->is_directory(error))continue;
            file::Snapshot snapshot;Preset preset;
            if(file::read(it->path()/L"Controls.tongue",snapshot)&&snapshot.exists&&decode(snapshot.bytes,preset))presets_.push_back(std::move(preset));
        }
        std::sort(presets_.begin(),presets_.end(),[](const auto &a,const auto &b){return a.name<b.name;});
    }
    std::filesystem::path directory_;std::vector<Preset> presets_;std::vector<Controls> history_;
    std::string message_;char name_[161]="My tongue pose";
    std::array<bool,5> limits_{};unsigned bone_=0;bool open_=false,gesture_=false,owns_undo_=false;
    std::atomic<bool> visible_{false},pointer_{false};
    Controls start_{};std::uint32_t epoch_=0;int selection_=-1;std::uint64_t saved_=0;
    pose_editor::UndoShortcut shortcut_;
    static constexpr const char *labels_[5]={"Tongue 1 - root","Tongue 2","Tongue 3 - middle","Tongue 4","Tongue 5 - tip"};
    static constexpr const char *axes_[3]={"Bend","Side-Side","Twist"};
};
}
