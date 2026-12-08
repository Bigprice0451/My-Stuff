#pragma once
#include <cstdio>
#include <limits>
#include <chrono>
#include "dlss5_backend.hpp"

namespace dlss5_controls {
// DLL/GPU compatibility is selected at installation. Presets never alter the
// game's DLSS/DLAA render percentage. Custom is kept separately from levels.
class Panel {
    using id = dlss5_backend::control_id;
    using snapshot = std::array<float, dlss5_backend::controls::field_count>;
    dlss5_backend::controls backend_;
    snapshot custom_{};
    bool loaded_ = false, custom_open_ = false;
    std::string error_;
    std::chrono::steady_clock::time_point last_observe_{};
    static constexpr std::array<float,3> intensities{.35f,.65f,1.f};
    struct setting { size_t index; float value; };
    // Conditional flicker/HUD fixes stay off. Render precedes SR; upstream
    // falls back to Upscaled for RR. Caps limit rather than replace game shadows.
    static constexpr setting preset_settings[] = {
        {id::structure,1}, {id::local_tone,1}, {id::broad_tone,.5f},
        {id::hook_point,1}, {id::passes,0}, {id::resolution_mode,0},
        {id::detail_stability,2}, {id::upsampling,0}, {id::adjust_look,1},
        {id::edit_strength,1}, {id::brighten,1}, {id::darken,1},
        {id::colour,0}, {id::hue,0}, {id::shadows,.5f},
        {id::midtones,1}, {id::highlights,1}, {id::max_brighten,.6f},
        {id::max_darken,.6f}, {id::max_colour,0}, {id::fine_detail,.85f},
        {id::detail_radius,1}, {id::halo_dark,.5f}, {id::halo_bright,.5f},
        {id::stabilize,0}, {id::character_mask,1}, {id::skin_independent,1},
        {id::skin_structure,.5f}, {id::dark_pedestal,2}
    };
    static void key(size_t index,char (&name)[32]) {
        std::snprintf(name,sizeof(name),"Control%02u",static_cast<unsigned>(index));
    }
    void load(reshade::api::effect_runtime *runtime) {
        if(loaded_ || !backend_.active) return;
        int schema=0;
        reshade::get_config_value(runtime,"PhotoStudio.DLSS5.Custom","Schema",schema);
        custom_.fill(std::numeric_limits<float>::quiet_NaN());
        for(size_t i=0;i<custom_.size();++i) {
            const auto &f=backend_.fields[i];
            if(!f.seen || i==id::enable || i==id::retired_upscaling) continue;
            float value=f.value; char name[32]; key(i,name);
            // Removed v4.7 global-tone input is not the new output tone limit.
            if(schema>=2 || i!=id::broad_tone)
                reshade::get_config_value(runtime,"PhotoStudio.DLSS5.Custom",name,value);
            custom_[i]=std::isfinite(value) && value>=f.min && value<=f.max &&
                (f.kind==0 || std::floor(value)==value) ? value : f.value;
        }
        loaded_=true;
    }
    void save_custom(reshade::api::effect_runtime *runtime) {
        for(size_t i=0;i<custom_.size();++i) {
            const auto &f=backend_.fields[i];
            if(i==id::enable || !f.seen) continue;
            custom_[i]=f.value; char name[32]; key(i,name);
            reshade::set_config_value(runtime,"PhotoStudio.DLSS5.Custom",name,custom_[i]);
        }
        reshade::set_config_value(runtime,"PhotoStudio.DLSS5.Custom","Schema",2);
    }
    void flush(reshade::api::effect_runtime *runtime) {
        backend_.tick(runtime);
        backend_.tick(runtime); // Subsequent original callback confirms readback.
    }
    bool apply(reshade::api::effect_runtime *runtime,const snapshot &values) {
        // Parents first: do not queue invisible children to unexpectedly apply later.
        for(size_t i : {id::character_mask,id::adjust_look,id::stabilize,id::resolution_mode})
            if(std::isfinite(values[i])) backend_.request(i,values[i]);
        flush(runtime);
        bool accepted=backend_.active;
        for(size_t i=0;i<values.size();++i)
            if(i!=id::enable && std::isfinite(values[i]) && backend_.fields[i].writable)
                accepted=backend_.request(i,values[i]) && accepted;
        flush(runtime);
        for(size_t i=0;i<values.size();++i)
            if(i!=id::enable && std::isfinite(values[i]) && backend_.fields[i].writable)
                accepted=(std::abs(backend_.fields[i].value-values[i])<.0001f) && accepted;
        return accepted && backend_.active;
    }
public:
    void observe(reshade::api::effect_runtime *runtime) {
        backend_.tick(runtime);
        if(backend_.valid && !backend_.active) backend_.tick(runtime); // Modern -> named classic UI.
        load(runtime);
    }
    const dlss5_backend::controls &readback() const { return backend_; }
    bool set_enabled(reshade::api::effect_runtime *runtime,bool enabled) {
        if(!backend_.request(id::enable,enabled?1.f:0.f)) return false;
        flush(runtime);
        return backend_.active && (backend_.fields[id::enable].value!=0)==enabled;
    }
    bool select_level(reshade::api::effect_runtime *runtime,int level) {
        if(!loaded_ || !backend_.active || level<0 || level>3) return false;
        if(level==3) return apply(runtime,custom_);
        snapshot settings;
        settings.fill(std::numeric_limits<float>::quiet_NaN());
        settings[id::intensity]=intensities[level];
        for(const auto &s:preset_settings) settings[s.index]=s.value;
        return apply(runtime,settings);
    }
    bool set_custom(reshade::api::effect_runtime *runtime,size_t index,float value) {
        if(index==id::enable || index>=custom_.size() || !backend_.fields[index].writable ||
            !backend_.request(index,value)) return false;
        flush(runtime);
        if(!backend_.active || std::abs(backend_.fields[index].value-value)>.0001f) return false;
        save_custom(runtime);
        return true;
    }
    void draw(reshade::api::effect_runtime *runtime) {
        // Upstream's large settings tree is evaluated at 10 Hz while visible.
        // User edits apply synchronously; no new gameplay-frame polling is added.
        auto now=std::chrono::steady_clock::now();
        if(now-last_observe_>=std::chrono::milliseconds(100)) { observe(runtime); last_observe_=now; }
        ImGui::TextUnformatted("DLSS 5 neural rendering (experimental)");
        bool enabled=backend_.active && backend_.fields[id::enable].value!=0;
        ImGui::BeginDisabled(!backend_.active);
        if(ImGui::Checkbox("Enable DLSS 5",&enabled))
            error_=set_enabled(runtime,enabled)?"":"DLSS 5 did not confirm that change.";
        ImGui::TextWrapped("Your graphics card's compatible model is selected automatically during installation. On/off, levels and Custom changes apply live and save across restarts.");
        ImGui::TextWrapped("Uses NVIDIA DLAA/DLSS inputs. First activation can pause while the model initializes. Neural rendering changes lighting/detail and can reduce FPS; turn it off to bypass it.");
        int level=3;
        for(size_t i=0;i<intensities.size();++i) {
            bool match=std::abs(backend_.fields[id::intensity].value-intensities[i])<.0001f;
            for(const auto &s:preset_settings)
                match=match && backend_.fields[s.index].seen && std::abs(backend_.fields[s.index].value-s.value)<.0001f;
            if(match) level=static_cast<int>(i);
        }
        if(ImGui::Combo("Neural rendering level",&level,"Subtle\0Balanced\0Strong\0Custom\0"))
            error_=select_level(runtime,level)?"":"Some settings could not be applied; current values are shown in Custom.";
        ImGui::TextWrapped("Levels limit changes to shadows, broad lighting and colour, using one pass before upscaling. They keep your game's render-resolution setting. Custom can override these choices.");
        if(ImGui::Button("Customize DLSS 5...")) custom_open_=true;
        ImGui::EndDisabled();
        if(!backend_.active) ImGui::TextWrapped("%s. Install the optional DLSS 5 component from this build first.",backend_.reason.c_str());
        if(!error_.empty()) ImGui::TextWrapped("%s",error_.c_str());
        if(backend_.active) ImGui::TextWrapped("Control readback: %s. RenoDX-DLSSNR reports whether neural evaluation is actually running.",enabled?"enabled":"off");
        if(custom_open_) {
            ImGui::SetNextWindowSize(ImVec2(560,650),ImGuiCond_FirstUseEver);
            if(ImGui::Begin("DLSS 5 - Custom",&custom_open_)) {
                ImGui::TextWrapped("Edits apply live and save your Custom setting. Choosing another level keeps it available. Inactive options become editable when their parent setting is enabled.");
                for(size_t i=0;i<backend_.fields.size();++i) {
                    const auto &f=backend_.fields[i];
                    if(i==id::enable || i==id::retired_upscaling || !f.seen) continue;
                    float value=f.value;
                    ImGui::BeginDisabled(!backend_.active || !f.writable);
                    bool edited=false;
                    if(f.kind==0) edited=ImGui::SliderFloat(f.label,&value,f.min,f.max,"%.3f");
                    else if(f.kind==1) { bool b=value!=0; edited=ImGui::Checkbox(f.label,&b); value=b?1.f:0.f; }
                    else {
                        std::array<const char *,16> names{};
                        for(size_t j=0;j<f.options.size() && j<names.size();++j) names[j]=f.options[j].c_str();
                        int index=static_cast<int>(value);
                        edited=ImGui::Combo(f.label,&index,names.data(),static_cast<int>(f.options.size())); value=static_cast<float>(index);
                    }
                    if(edited) error_=set_custom(runtime,i,value)?"":"That setting did not confirm the requested value.";
                    ImGui::EndDisabled();
                }
            }
            ImGui::End();
        }
        ImGui::Separator();
    }
};
}
