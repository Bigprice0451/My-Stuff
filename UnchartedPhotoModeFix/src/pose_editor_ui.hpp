#pragma once

#include "pose_editor_store.hpp"
#include "body_pose_runtime.hpp"
#include "native_photo_projection.hpp"
#include "reshade_imgui_abi.hpp"
#include "photo_studio_layout.hpp"
#include "reshade_camera_input.hpp"
#include "pose_editor_popup_layout.hpp"
#include "pose_editor_undo_shortcut.hpp"
#include "pose_editor_marker_layout.hpp"
#include "pose_editor_surface.generated.hpp"
#include "native_body_export_identity.hpp"
#include "native_face_export_job.hpp"
#include "pose_thumbnail.hpp"
#include "thumbnail_capture.hpp"
#include "pose_preview_ui.hpp"
#include <shellapi.h>

namespace pose_editor
{
// ReShade-thread controller. Native runtime calls only receive copied records
// and epoch tokens; storage and ImGui state never enter animation callbacks.
class Panel
{
public:
    void initialize(const std::filesystem::path &path,const body_pose::PoseView *library,
                    std::size_t count,std::span<const std::string_view> source_ids)
    {
        store_path_=path;
        // Optional external export is not shipped in the public package. Check
        // once at startup, never from the drawing or animation hot paths.
        std::error_code export_error;
        export_available_=std::filesystem::is_regular_file(path.parent_path()/L"UnchartedPhotoModeFix.DazExport.ini",export_error);
        if(!make_source_key(native_body::source_id,native_body::source,native_key_))
        {status_="The native pose rig fingerprint could not be read.";return;}
        library_=library; count_=count; keys_.clear();
        if (!library || count!=source_ids.size()) {status_="Pose source metadata did not validate.";return;}
        for (std::size_t i=0;i<count;++i)
        {
            SourceKey key;
            if (!library[i].descriptor || !make_source_key(source_ids[i],*library[i].descriptor,key))
            {keys_.clear();status_="The original pose fingerprints could not be read.";return;}
            keys_.push_back(std::move(key));
        }
        const auto result=store_.load(store_path_);
        if (!result)status_=result.message;
    }

    void select_base(body_pose::Runtime &runtime,std::size_t index,std::uint32_t epoch)
    {
        active_custom_=0; active_epoch_=epoch; active_source_=static_cast<int>(index);
        if (index<keys_.size())
            if (const auto saved=store_.override_for(keys_[index]))
            {pending_selection_=runtime.request_user_pose(index,saved->record,epoch);awaiting_load_=pending_selection_;
             status_=pending_selection_ ? "Loading your saved changes..." : "The frozen pose session changed. Select the pose again.";return;}
        runtime.request(static_cast<int>(index),epoch);pending_selection_=false;awaiting_load_=false;status_.clear();
    }

    void draw_saved_choices(body_pose::Runtime &runtime,const body_pose::Runtime::Snapshot &body,
                            reshade::api::effect_runtime *display,pose_preview::Panel &previews)
    {
        finish_loading(runtime);
        synchronize_selection(body.epoch,body.selected);
        const auto active=store_.find(active_custom_);
        if (active)ImGui::TextWrapped("Custom pose: %s",active->record.name.c_str());
        const auto saved=store_.list();
        const bool any=std::any_of(saved.begin(),saved.end(),[](const auto &p){return p.record.custom;});
        if (!any)return;
        ImGui::BeginDisabled(!body.frozen);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##saved_custom_poses",active ? active->record.name.c_str() : "Choose a saved custom pose",
                              ImGuiComboFlags_HeightLarge))
        {
            for (const auto &entry:saved)
            {
                if (!entry.record.custom)continue;
                const auto source=source_index(entry.record.source);
                ImGui::PushID(static_cast<int>(entry.id));
                ImGui::BeginDisabled(source<0);
                if (ImGui::Selectable(entry.record.name.c_str(),entry.id==active_custom_))
                {
                    if (runtime.request_user_pose(source,entry.record,body.epoch))
                    {
                        pending_selection_=true;awaiting_load_=true;active_custom_=entry.id;active_source_=source;active_epoch_=body.epoch;
                        status_="Loading "+entry.record.name+"...";
                    }
                    else status_="The frozen pose session changed. Select the saved pose again.";
                }
                ImGui::EndDisabled();
                preview_record(display,previews,entry.record);
                if (source<0 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("This saved pose belongs to a different original library version.");
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        else if(active)preview_record(display,previews,active->record);
        ImGui::EndDisabled();
    }

    void hover_pose(reshade::api::effect_runtime *display,pose_preview::Panel &previews,std::size_t index,const char *label)
    {
        if(!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort|ImGuiHoveredFlags_AllowWhenDisabled))return;
        if(index<keys_.size())if(const auto edited=store_.override_for(keys_[index]))
        {preview_record(display,previews,edited->record);return;}
        previews.hover(display,index,label);
    }

    bool thumbnail_pending()const{return thumbnail_id_!=0||capture_request_!=0;}
    void cancel_thumbnail(){thumbnail_id_=0;thumbnail_job_.cancel();}
    void capture_thumbnail(thumbnail_capture::Host &host,reshade::api::effect_runtime &display,
        reshade::api::color_space color,body_pose::Runtime &runtime,pose_preview::Panel &previews)
    {
        finish_loading(runtime);
        if(!thumbnail_id_)return;
        try
        {
            const auto same_pose=[&] {
                const auto body=runtime.snapshot();const auto editor=runtime.editor_snapshot();
                return body.frozen&&body.epoch==thumbnail_epoch_&&body.selected==thumbnail_selection_&&
                    (body.selected<0||(!editor.dragging&&editor.revision==thumbnail_revision_));
            };
            if(!same_pose()){status_="Pose saved; its thumbnail was cancelled because the pose changed.";cancel_thumbnail();return;}
            photo_thumbnail::Image image;
            const auto result=thumbnail_job_.step(host,display,color,thumbnail_epoch_,thumbnail_camera::Kind::body,image);
            if(result==thumbnail_camera::Status::waiting)return;
            const auto saved=store_.find(thumbnail_id_);
            const auto filename=saved?pose_thumbnail::filename(saved->record):std::string{};
            if(result==thumbnail_camera::Status::ready&&same_pose()&&!filename.empty()&&
               pose_thumbnail::save(store_path_.parent_path()/filename,image))
            {status_="Pose and automatic body thumbnail saved. Your camera is restored.";previews.invalidate();}
            else status_="Pose saved; the automatic thumbnail could not be captured. Your camera is restored.";
            cancel_thumbnail();
        }
        catch(const std::exception &){cancel_thumbnail();status_="Pose saved; thumbnail capture failed. Your camera is restored.";}
    }

    void draw_controls(body_pose::Runtime &runtime)
    {
        finish_loading(runtime);
        const auto state=runtime.editor_snapshot();
        if(parameter_drag_&&(!state.dragging||state.session!=parameter_drag_.session))finish_parameter_edit(runtime,true);
        synchronize_selection(state.session.epoch,state.session.pose);
        ImGui::TextWrapped("Choose a saved or library pose to edit, or save the current frozen game pose below. Move the camera to adjust from another side.");
        ImGui::BeginDisabled(!state.available);
        if (ImGui::Checkbox("Show pose controls",&show_) && !show_)cancel(runtime);
        ImGui::Checkbox("Show finger controls",&show_fingers_);
        ImGui::Checkbox("Hide overlapping controls",&hide_overlaps_);
        ImGui::Checkbox("Hide controls behind Chloe",&hide_behind_body_);
        ImGui::TextWrapped("Left-drag a dot to pose; hold Shift for fine movement. Red lock: hold the point in place. Blue lock: this bone's limits. Three lines: nearby sliders. Hover a dot to give its buttons room. Hidden parts remain in Body controls below. Controls stay available after Home closes ReShade. Right-drag to look; middle-drag to pan; WASD and Q/E move the camera outside panels.");
        ImGui::BeginDisabled(state.dragging);
        bool limits=state.use_joint_limits;
        if(ImGui::Checkbox("Use joint limits",&limits))runtime.set_editor_joint_limits(state.token(),limits);
        ImGui::EndDisabled();
        if(!state.use_joint_limits)ImGui::TextWrapped("Limits are off for this pose session. Re-enabling them keeps your current pose.");
        ImGui::BeginDisabled(!state.undo_depth || state.dragging);
        if (ImGui::Button("Undo edit (Ctrl+Z)"))runtime.undo_editor(state.token());
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!state.modified || state.dragging);
        if (ImGui::Button("Reset to original pose"))
        {runtime.undo_editor(state.token(),true);status_="Starting pose restored in this session. Saved poses are unchanged.";}
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::Text("Undo history: %zu / %zu changes",state.undo_depth,undo_capacity);
        if (!state.available)ImGui::TextWrapped("Freeze Chloe to save her current game or cutscene pose. Select a saved pose to edit it.");
        if (state.dragging)ImGui::TextWrapped("Finish the current drag or number edit. Hair and necklace settle after the edit.");
        if (last_clamped_)ImGui::TextWrapped("The last movement reached the limb's natural reach limit.");
        if (state.edit_status!=EditStatus::okay)ImGui::TextWrapped("%s",edit_status_text(state.edit_status));

        ImGui::PushID("retained_scale_summary");
        draw_retained_scale(runtime);
        ImGui::PopID();

        ImGui::Separator();
        ImGui::TextUnformatted("Body controls");
        ImGui::BeginDisabled(!state.available || state.dragging);
        ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##body_part",rig::rotation_labels[rotation_joint_],ImGuiComboFlags_HeightLarge))
        {
            for(std::size_t i=0;i<rig::control_inputs.size();++i)
            {
                // Helpers have no independent channels. Every editable leg,
                // body, wrist and finger joint shares this one selector.
                if(!rig::rotation_controls[i].supported)continue;
                if(ImGui::Selectable(rig::rotation_labels[i],rotation_joint_==static_cast<int>(i)))
                    rotation_joint_=static_cast<int>(i);
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        draw_joint_limits(runtime,state,rig::control_inputs[rotation_joint_]);
        draw_rotation(runtime,state,rig::control_inputs[rotation_joint_],"body");
        ImGui::TextWrapped("Choose a body part above. Drag its sliders or type a value in degrees. Ctrl+Z reverses one complete edit, even with Home closed. History belongs to the current frozen pose session.");

        ImGui::Separator();
        ImGui::TextUnformatted("Save your pose");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##new_pose_name","Name for a new pose",new_name_,sizeof(new_name_));
        const auto body=runtime.snapshot();
        ImGui::BeginDisabled(!body.frozen||body.selected>=0||capture_request_||export_job_.busy()||!store_.can_save());
        if(ImGui::Button("Save current game pose and thumbnail"))
        {
            if(!valid_name(new_name_))status_="Enter a name for the captured pose.";
            else if(runtime.request_game_pose_capture(body.epoch))
            {
                capture_request_=runtime.game_pose_capture().request;capture_epoch_=body.epoch;
                capture_name_=new_name_;capture_deadline_=GetTickCount64()+5000;
                status_="Capturing the frozen body and fingers...";
            }
            else status_="The frozen pose changed. Try saving again.";
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("Captures the frozen game or cutscene pose and its thumbnail.");
        ImGui::BeginDisabled(!state.available || state.dragging || !store_.can_save());
        if (ImGui::Button("Save as new pose"))
        {
            Record record;
            if (!runtime.export_editor(state.token(),new_name_,true,record))status_="Use a name and finish the current edit before saving.";
            else
            {
                const auto result=store_.save_custom(record);
                report(result,"New custom pose saved.");
                if (result){queue_thumbnail(result.id,runtime);active_custom_=result.id;active_source_=state.session.pose;active_epoch_=state.session.epoch;new_name_[0]=0;
                    if(record.source==native_key_)start_export(result.id);}
            }
        }
        if (active_custom_)
        {
            const auto saved=store_.find(active_custom_);
            if (saved && ImGui::Button("Save changes to this custom pose"))
            {
                Record record;
                if (runtime.export_editor(state.token(),saved->record.name,true,record))
                {
                    const auto result=store_.update(saved->id,std::move(record));report(result,"Custom pose updated.");
                    if(result)queue_thumbnail(result.id,runtime);
                    if(result&&saved->record.source==native_key_)start_export(saved->id);
                }
                else status_="The pose changed before saving. Try again.";
            }
        }
        else if (state.session.pose!=native_body::pose_index&&ImGui::Button("Save changes to this product pose"))
        {
            Record record;
            const char *label=state.session.pose>=0 && static_cast<std::size_t>(state.session.pose)<count_
                ? library_[state.session.pose].label : "";
            if (runtime.export_editor(state.token(),label,false,record))
            {
                const auto result=store_.save_override(std::move(record));
                report(result,"Changes saved. Selecting this product pose will apply them.");
                if(result)queue_thumbnail(result.id,runtime);
            }
            else status_="The pose changed before saving. Try again.";
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("Each save briefly frames the whole body for its thumbnail, then restores your camera. Original product poses remain recoverable; your edits are stored separately.");

        if (ImGui::TreeNode("Manage saved poses"))
        {
            const auto saved=store_.list();
            auto chosen=store_.find(managed_id_);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##manage_pose",chosen ? chosen->record.name.c_str() : "Choose a saved pose"))
            {
                for (const auto &entry:saved)
                {
                    ImGui::PushID(static_cast<int>(entry.id));
                    const auto label=entry.record.name+(entry.record.custom ? "" : " (product changes)");
                    if (ImGui::Selectable(label.c_str(),managed_id_==entry.id))
                    {managed_id_=entry.id;copy_name(rename_,entry.record.name);}
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            chosen=store_.find(managed_id_);
            if(export_available_)
            {
                ImGui::BeginDisabled(!chosen||chosen->record.source!=native_key_||export_job_.busy());
                if(ImGui::Button("Export saved game pose")&&chosen)start_export(chosen->id);
                ImGui::EndDisabled();
            }
            ImGui::BeginDisabled(!chosen || !store_.can_save());
            ImGui::BeginDisabled(!chosen || !chosen->record.custom);
            ImGui::InputText("New name",rename_,sizeof(rename_));
            if (ImGui::Button("Rename saved pose") && chosen)report(store_.rename(chosen->id,rename_),"Saved pose renamed.");
            ImGui::EndDisabled();
            if (ImGui::Button("Delete saved pose or product changes") && chosen)
            {
                const auto result=store_.remove(chosen->id);report(result,"Saved entry deleted; the previous file is kept as a backup.");
                if (result){if(active_custom_==chosen->id)active_custom_=0;managed_id_=0;}
            }
            ImGui::EndDisabled();
            ImGui::TextWrapped("Deleting an entry leaves the current on-screen edit in place until you reset or choose another pose.");
            if (ImGui::Button("Reload saved poses"))
            {report(store_.load(store_path_),"Saved poses reloaded. Choose a pose to apply it.");active_custom_=0;}
            ImGui::TextWrapped("File: UnchartedPhotoModeFix.Poses.txt beside the mod. The previous successful save is .bak.");
            ImGui::TreePop();
        }
        if (!status_.empty())ImGui::TextWrapped("%s",status_.c_str());
        if(!export_job_.message().empty())ImGui::TextWrapped("%s",export_job_.message().c_str());
        if(export_job_.state()==native_face::ExportJob::State::complete&&ImGui::Button("Open exported pose folder"))
            ShellExecuteW(nullptr,L"open",export_job_.output().c_str(),nullptr,nullptr,SW_SHOWNORMAL);
    }

    // Only called inside the registered Photo Studio window. The independent
    // viewport callback has no current window from which to read a panel rect.
    void observe_panel()
    {
        const auto panel=photo_studio_layout::observe();
        panel_position_=panel.position;panel_size_=panel.size;panel_frame_=panel.frame;
    }

    bool pointer_owned() const { return pointer_owned_.load(std::memory_order_acquire); }
    bool cursor_mode() const { return cursor_mode_.load(std::memory_order_acquire); }
    pose_editor_camera::Input camera_input(std::uint64_t now,std::uint64_t focus,std::uint32_t epoch)
    {return camera_input_.consume(now,focus,epoch);}

    // Runs in reshade_overlay, including frames in which Home is closed.
    // Returns whether ReShade should block native input/cursor warping. A held
    // right button hands the viewport back to the existing free camera.
    bool draw_handles(body_pose::Runtime &runtime,cloth_pose::Runtime &cloth,const native_photo_projection::Runtime &projection_runtime,
                      bool foreground,bool overlay_open,std::uint64_t focus,reshade::api::effect_runtime &host,bool other_editor_owns_undo=false)
    {
        finish_loading(runtime);
        pointer_owned_.store(false,std::memory_order_release);
        cursor_mode_.store(false,std::memory_order_release);
        if(parameter_drag_ && parameter_frame_<ImGui::GetFrameCount()-1)finish_parameter_edit(runtime,!foreground);
        auto status=runtime.editor_status();
        auto &io=ImGui::GetIO();
        const bool undo_allowed=!other_editor_owns_undo && foreground && status.available && status.undo_depth &&
            !status.dragging && !drag_ && !parameter_drag_ && !io.WantTextInput && !ImGui::IsAnyItemActive();
        if(undo_shortcut_.update(host.is_key_down(VK_CONTROL),host.is_key_down('Z'),
            host.is_key_down(VK_SHIFT)||host.is_key_down(VK_MENU),undo_allowed,focus))
        {
            if(runtime.undo_editor(status.token()))last_clamped_=false;
        }
        if (!foreground){cancel(runtime);return false;}
        if (!show_){if(drag_)cancel(runtime);camera_input_.publish({});return false;}
        // Full marker geometry is needed only when it will actually be drawn.
        // Hidden-editor Undo above still uses a fresh guarded command token.
        auto state=runtime.editor_snapshot();
        if (!state.available)
        {surface_visibility_.invalidate();cancel(runtime);return false;}
        if (drag_ && (!state.dragging || drag_.session!=state.session))drag_={};
        if(popup_handle_>=0&&popup_session_!=state.session)close_popup(runtime);
        native_photo_projection::Snapshot projection;
        if (!projection_runtime.read(projection)){cancel(runtime);return false;}
        const auto size=io.DisplaySize;
        const bool camera_button=ImGui::IsMouseDown(ImGuiMouseButton_Right)||ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        const bool cursor=state.dragging || !ImGui::IsMouseDown(ImGuiMouseButton_Right)||ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        cursor_mode_.store(cursor,std::memory_order_release);
        if (cursor)io.MouseDrawCursor=true;
        const bool panel_visible=panel_frame_==ImGui::GetFrameCount();
        const float body_radius=std::max(7.0f,ImGui::GetFontSize()*.48f);
        if (drag_ && (size.x!=drag_size_.x || size.y!=drag_size_.y))cancel(runtime);
        const bool popup_hovered=draw_joint_popup(runtime,state,projection,size);
        const bool panel_hovered=popup_hovered||ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow);
        if(hide_behind_body_)
        {
            if(surface_session_!=state.session||surface_revision_!=state.revision)
            {surface_visibility_.invalidate();surface_session_=state.session;surface_revision_=state.revision;}
            if(cloth.surface_frame(state.session.epoch,state.session.pose,state.revision,surface_frame_))
            {surface_visibility_.update(surface_frame_);surface_read_time_=GetTickCount64();}
            else if(GetTickCount64()-surface_read_time_>500)surface_visibility_.invalidate();
        }
        const surface::Vec3 camera{projection.origin[0],projection.origin[1],projection.origin[2]};
        std::array<std::array<float,2>,handle_count> screens{};
        std::array<marker_layout::Candidate,handle_count> candidates{};
        std::array<popup_layout::Rect,2> panels{};
        if(panel_visible)panels[0]={panel_position_.x,panel_position_.y,panel_size_.x,panel_size_.y};
        if(popup_rect_)panels[1]=*popup_rect_;
        int hovered_dot=-1;float dot_distance=1;
        int nearest=-1,nearest_action=0;float nearest_distance=1;
        for(const auto &handle:state.handles)
        {
            const auto index=static_cast<unsigned>(handle.id);
            const float radius=marker_radius(index,body_radius);
            if(finger_handle(index)&&!show_fingers_)continue;
            auto &screen=screens[index];
            if(!native_photo_projection::project(projection,{handle.world.x,handle.world.y,handle.world.z},size.x,size.y,screen))continue;
            if(hide_behind_body_&&!surface_visibility_.visible(camera,handle.world,surface_regions(index)))continue;
            const auto delta=subtract(handle.world,{camera.x,camera.y,camera.z});
            const float depth=delta.x*projection.forward[0]+delta.y*projection.forward[1]+delta.z*projection.forward[2];
            candidates[index]={screen[0],screen[1],radius,depth,drag_&&handle.id==drag_handle_?3:popup_handle_==int(index)?1:0,true};
            const float dx=io.MousePos.x-screen[0],dy=io.MousePos.y-screen[1],distance=(dx*dx+dy*dy)/(radius*radius);
            if(!camera_button&&!panel_hovered&&distance<dot_distance)
            {dot_distance=distance;hovered_dot=int(index);}
        }
        // Keep shortcuts stable while moving from a dot to its locks/menu.
        if(hovered_dot<0&&hovered_handle_>=0&&candidates[hovered_handle_].visible&&!camera_button&&!panel_hovered)
        {
            const auto &c=candidates[hovered_handle_];
            if(io.MousePos.x>=c.x-c.radius*6.4f&&io.MousePos.x<=c.x+c.radius*3.7f&&std::abs(io.MousePos.y-c.y)<=c.radius+3)
                hovered_dot=hovered_handle_;
        }
        hovered_handle_=hovered_dot;
        if(hovered_dot>=0)candidates[hovered_dot].priority=std::max(2,candidates[hovered_dot].priority);
        auto controls=marker_layout::arrange(candidates,{0,0,size.x,size.y},panels);
        if(!hide_overlaps_)
        {
            for(unsigned i=0;i<handle_count;++i)
            {
                controls[i]=0;if(!candidates[i].visible)continue;
                for(int action=-2;action<=1;++action)
                {
                    const auto rect=marker_layout::bounds(candidates[i],action);bool clear=popup_layout::contains({0,0,size.x,size.y},rect);
                    for(auto panel:panels)if(popup_layout::valid(panel)&&popup_layout::overlaps(rect,panel))clear=false;
                    if(clear)controls[i]|=1u<<(action+2);
                }
            }
        }
        for(unsigned index=0;index<handle_count;++index)
        {
            const auto &screen=screens[index];const auto &candidate=candidates[index];
            const float radius=candidate.radius,icon_offset=radius*2.7f;
            for(int action=-2;action<=1;++action)if(controls[index]&(1u<<(action+2)))
            {
                const float dx=io.MousePos.x-screen[0]-action*icon_offset,dy=io.MousePos.y-screen[1],distance=(dx*dx+dy*dy)/(radius*radius);
                if(!camera_button&&!panel_hovered&&!ImGui::IsAnyItemActive()&&distance<nearest_distance)
                {nearest=static_cast<int>(index);nearest_action=action;nearest_distance=distance;}
            }
        }
        // Small individual hit windows leave the rest of the viewport usable.
        // Do not place a marker over the ReShade panel's controls.
        for (const auto &handle:state.handles)
        {
            const bool active=drag_ && handle.id==drag_handle_;
            const auto index=static_cast<unsigned>(handle.id);
            const float radius=marker_radius(index,body_radius),icon_offset=radius*2.7f;
            if(!(controls[index]&4))continue;
            auto screen=screens[index];
            if (active)screen=drag_marker_;
            char window[48];std::snprintf(window,sizeof(window),"##chloe_pose_handle_%u",static_cast<unsigned>(handle.id));
            ImGui::SetNextWindowPos({screen[0]-icon_offset*2-radius-3,screen[1]-radius-3});
            ImGui::SetNextWindowSize({icon_offset*3+radius*2+6,radius*2+6});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0);
            constexpr auto flags=ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove|
                ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoBackground|
                ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav;
            ImGui::Begin(window,nullptr,flags|ImGuiWindowFlags_NoInputs);
            const bool hovered=nearest==static_cast<int>(index);
            if (hovered)pointer_owned_.store(true,std::memory_order_release);
            auto *draw=ImGui::GetWindowDrawList();
            const ImU32 color=active ? IM_COL32(255,205,65,255) :
                finger_handle(index) ? IM_COL32(112,235,159,235) :
                index<4 ? IM_COL32(89,211,255,235) : IM_COL32(189,146,255,235);
            draw->AddCircleFilled({screen[0],screen[1]},radius,IM_COL32(10,16,24,175));
            if(spine_marker(index))draw_spine(*draw,{screen[0],screen[1]},radius,color);
            else
            {draw->AddCircle({screen[0],screen[1]},radius,color,20,hovered ? 3.0f : 2.0f);draw->AddCircleFilled({screen[0],screen[1]},2.0f,color);}
            draw_marker_icons(*draw,{screen[0],screen[1]},radius,icon_offset,handle.locked,handle.limited,controls[index],color);
            if (hovered && !drag_)ImGui::SetTooltip("%s: %s",handle.name,nearest_action==-2?
                (handle.limited?"Disable this bone's limits":"Enable this bone's limits"):nearest_action==-1?
                (handle.locked?"Unlock position":"Lock position while posing"):nearest_action>0?"Open adjustment sliders":
                handle.locked?"Position locked; use sliders to rotate":"Drag to pose; hold Shift for finer movement");
            if(hovered&&ImGui::IsMouseClicked(ImGuiMouseButton_Left)&&!state.dragging&&!drag_&&nearest_action)
            {
                if(nearest_action==-2)runtime.set_editor_joint_limit_enabled(runtime.editor_snapshot().token(),handle_input(handle.id),!handle.limited);
                else if(nearest_action==-1)runtime.set_editor_pin(runtime.editor_snapshot().token(),handle.id,!handle.locked);
                else open_popup(runtime,state,handle);
            }
            if (hovered && !nearest_action && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !state.dragging && !drag_)
            {
                native_photo_projection::Vec3 origin{},direction{};Vec3 hit{};
                const Vec3 normal{projection.forward[0],projection.forward[1],projection.forward[2]};
                if (native_photo_projection::ray(projection,{io.MousePos.x,io.MousePos.y},size.x,size.y,origin,direction) &&
                    ray_plane({origin[0],origin[1],origin[2]},{direction[0],direction[1],direction[2]},handle.world,normal,hit))
                {
                    drag_=runtime.begin_editor_drag(handle.id,state.token());
                    if (drag_)
                    {
                        drag_handle_=handle.id;drag_projection_=projection;drag_size_=size;drag_marker_=screen;
                        drag_plane_=handle.world;drag_normal_=normal;last_clamped_=false;
                        drag_last_hit_=hit;drag_target_=handle.world;
                    }
                }
            }
            ImGui::End();ImGui::PopStyleVar(2);
        }
        if (drag_)
        {
            pointer_owned_.store(true,std::memory_order_release);
            native_photo_projection::Vec3 origin{},direction{};Vec3 hit{};
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                native_photo_projection::ray(drag_projection_,{io.MousePos.x,io.MousePos.y},size.x,size.y,origin,direction) &&
                ray_plane({origin[0],origin[1],origin[2]},{direction[0],direction[1],direction[2]},drag_plane_,drag_normal_,hit))
            {
                drag_target_=drag_target_+subtract(hit,drag_last_hit_)*(io.KeyShift?.1f:1.0f);drag_last_hit_=hit;
                const auto result=runtime.update_editor_drag(drag_,drag_target_);
                if (!result.accepted)
                {
                    // A limit stops movement at the last accepted preview;
                    // keep the grab so dragging back can recover naturally.
                    if(result.status==EditStatus::rotation_limit||result.status==EditStatus::pin_conflict)
                        ImGui::SetTooltip("%s",edit_status_text(result.status));
                    else cancel(runtime);
                }
                else
                {
                    last_clamped_=result.clamped;
                    const auto updated=runtime.editor_snapshot();
                    if (updated.available)
                    {
                        const auto world=updated.handles[static_cast<unsigned>(drag_handle_)].world;
                        native_photo_projection::project(projection,{world.x,world.y,world.z},size.x,size.y,drag_marker_);
                    }
                }
            }
            if (drag_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {runtime.finish_editor_drag(drag_,false);drag_={};}
        }
        pose_editor_camera::Input input;
        input.owned=true;input.epoch=state.session.epoch;input.focus=focus;input.time_ms=GetTickCount64();
        input.allowed=!state.dragging&&!drag_&&!parameter_drag_&&!panel_hovered&&!ImGui::IsAnyItemActive()&&!io.WantTextInput;
        if(input.allowed)
        {
            pose_editor_camera::sample_controls(input,host,overlay_open);
            // Pan at Chloe's depth using the same render projection as the
            // markers. The scene follows the dragged cursor in screen space.
            const auto anchor=state.handles[static_cast<unsigned>(Handle::left_hand)].world;
            const native_photo_projection::Vec3 delta{anchor.x-projection.origin[0],anchor.y-projection.origin[1],anchor.z-projection.origin[2]};
            const float depth=std::clamp(native_photo_projection::dot(delta,projection.forward),.05f,100.0f);
            input.pan_metres_per_pixel=std::min(1.0f,2*depth/(std::max(1.0f,size.x)*projection.horizontal_cotangent));
        }
        camera_input_.publish(input);
        return cursor;
    }

    void cancel(body_pose::Runtime &runtime)
    {
        if(drag_)runtime.finish_editor_drag(drag_,true);
        finish_parameter_edit(runtime,true);
        close_popup(runtime);
        drag_={};pointer_owned_.store(false,std::memory_order_release);cursor_mode_.store(false,std::memory_order_release);
        camera_input_.publish({});
    }

private:
    void preview_record(reshade::api::effect_runtime *display,pose_preview::Panel &previews,const Record &record)
    {
        if(!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort|ImGuiHoveredFlags_AllowWhenDisabled))return;
        const auto file=pose_thumbnail::filename(record);
        if(!file.empty())previews.hover_image(display,store_path_.parent_path()/file,record.name.c_str(),nullptr,
            "Automatic body view captured when this pose was saved. Older poses receive a preview when saved again.");
    }
    Store store_;
    std::filesystem::path store_path_; // Keep the recovery destination even if initial parsing fails.
    const body_pose::PoseView *library_=nullptr;
    std::size_t count_=0;
    std::vector<SourceKey> keys_;
    SourceKey native_key_{};
    native_face::ExportJob export_job_;
    bool export_available_=false;
    std::uint64_t capture_request_=0,capture_deadline_=0;
    thumbnail_capture::Job thumbnail_job_;
    std::uint64_t thumbnail_id_=0,thumbnail_revision_=0;
    std::uint32_t thumbnail_epoch_=0;int thumbnail_selection_=-1;
    std::uint32_t capture_epoch_=0;
    std::string capture_name_;
    std::string status_;
    char new_name_[161]{},rename_[161]{};
    std::uint64_t active_custom_=0,managed_id_=0;
    std::uint32_t active_epoch_=0;
    int active_source_=-1;
    int rotation_joint_=0;
    bool show_=false,show_fingers_=true,last_clamped_=false,pending_selection_=false,awaiting_load_=false;
    bool hide_overlaps_=true,hide_behind_body_=true;
    int hovered_handle_=-1;
    surface::Frame surface_frame_{};
    surface::Visibility surface_visibility_{surface::data::mesh};
    Session surface_session_{};std::uint64_t surface_revision_=0,surface_read_time_=0;
    DragToken drag_{},parameter_drag_{};
    ImGuiID parameter_widget_=0;
    int parameter_frame_=-1;
    pose_editor_camera::Channel camera_input_;
    UndoShortcut undo_shortcut_;
    Handle drag_handle_{};
    native_photo_projection::Snapshot drag_projection_{};
    Vec3 drag_plane_{},drag_normal_{},drag_last_hit_{},drag_target_{};
    ImVec2 drag_size_{};
    ImVec2 panel_position_{},panel_size_{};
    int panel_frame_=-1;
    std::atomic<bool> pointer_owned_=false,cursor_mode_=false;
    std::array<float,2> drag_marker_{};
    JointLimits limit_draft_{};Session limit_session_{};
    std::uint16_t limit_input_=body_pose::joint_count;bool limit_error_=false;
    static float marker_radius(unsigned index,float body_radius)
    {
        if(finger_handle(index))return body_radius*.8f*.93f;
        if(index<2)return body_radius*.8f;
        const auto *control=joint_rotation::control(handle_input(static_cast<Handle>(index)));
        const std::string_view name=control?control->source_name:"";
        const bool center=!name.empty()&&!name.starts_with("l_")&&!name.starts_with("r_");
        const bool reduced=name=="hip"||name=="pelvis"||name.starts_with("spine");
        return body_radius*(center?.92f:1.0f)*(reduced?.88f:1.0f);
    }
    static bool spine_marker(unsigned index)
    {
        const auto *control=joint_rotation::control(handle_input(static_cast<Handle>(index)));
        return control&&std::string_view(control->source_name).starts_with("spine");
    }
    static std::uint32_t surface_regions(unsigned index)
    {
        const auto input=handle_input(static_cast<Handle>(index));
        // The four segment-midpoint controls belong to that segment alone;
        // unlike its pivot, a thigh midpoint is not contained by pelvis skin.
        if(index>=tip_handle_end&&rig::joint_handles[index-tip_handle_end].offset!=std::array<float,3>{})
            return input<surface::data::interior_masks.size()?surface::data::interior_masks[input]:0;
        return input<surface::data::input_masks.size()?surface::data::input_masks[input]:0;
    }
    static void draw_spine(ImDrawList &draw,ImVec2 center,float radius,ImU32 color)
    {
        draw.AddLine({center.x,center.y-radius*.9f},{center.x,center.y+radius*.9f},color,1.3f);
        for(int row=-1;row<=1;++row)
        {
            const float y=center.y+row*radius*.58f,x=center.x+row*radius*.1f,w=radius*.48f;
            draw.AddRectFilled({x-w,y-radius*.17f},{x+w,y+radius*.17f},color,1.0f);
            draw.AddLine({x-w*1.5f,y},{x+w*1.5f,y},color,1.2f);
        }
    }
    int popup_handle_=-1;Session popup_session_{};
    std::uint16_t popup_input_=body_pose::joint_count;
    std::optional<popup_layout::Rect> popup_rect_;
    bool popup_manual_=false;
    Vec3 popup_position_origin_{};
    DragToken position_drag_{};ImGuiID position_widget_=0;
    void close_popup(body_pose::Runtime &runtime)
    {
        if(position_drag_)runtime.finish_editor_drag(position_drag_,true);
        position_drag_={};position_widget_=0;popup_handle_=-1;popup_rect_.reset();popup_manual_=false;
    }
    void open_popup(body_pose::Runtime &runtime,const Snapshot &state,const HandleView &handle)
    {
        finish_parameter_edit(runtime,false);close_popup(runtime);
        popup_handle_=static_cast<int>(handle.id);popup_input_=handle_input(handle.id);
        popup_session_=state.session;popup_position_origin_=handle.world;
    }
    static void draw_lock(ImDrawList &draw,float x,float y,float radius,bool locked,ImU32 color)
    {
        const float r=radius*.6f;
        draw.AddCircleFilled({x,y},radius,IM_COL32(10,16,24,175));
        if(locked)draw.AddRectFilled({x-r,y},{x+r,y+r},color,1);
        else draw.AddRect({x-r,y},{x+r,y+r},color,1,0,1.5f);
        // Open and closed shackles are drawn as lines, independent of font glyphs.
        draw.AddLine({x-r*.65f,y},{x-r*.65f,y-r},color,1.5f);
        draw.AddLine({x-r*.65f,y-r},{x+r*.65f,y-r},color,1.5f);
        draw.AddLine({x+r*.65f,y-r},{x+r*.65f,y-(locked?0:r*.45f)},color,1.5f);
    }
    static void draw_marker_icons(ImDrawList &draw,ImVec2 center,float radius,float offset,bool locked,bool limited,
                                  std::uint8_t visible,ImU32 color)
    {
        if(visible&1)draw_lock(draw,center.x-offset*2,center.y,radius,limited,IM_COL32(74,159,255,255));
        if(visible&2)draw_lock(draw,center.x-offset,center.y,radius,locked,IM_COL32(255,91,101,255));
        if(!(visible&8))return;
        const float y=center.y,r=radius*.6f;
        draw.AddCircleFilled({center.x+offset,y},radius,IM_COL32(10,16,24,175));
        for(int line=-1;line<=1;++line)
            draw.AddLine({center.x+offset-r,y+line*r*.65f},{center.x+offset+r,y+line*r*.65f},color,1.6f);
    }
    bool draw_joint_popup(body_pose::Runtime &runtime,const Snapshot &state,
                          const native_photo_projection::Snapshot &projection,ImVec2 size)
    {
        if(popup_handle_<0||static_cast<unsigned>(popup_handle_)>=handle_count)return false;
        const auto &handle=state.handles[popup_handle_];
        std::array<float,2> anchor{};
        if(!native_photo_projection::project(projection,{handle.world.x,handle.world.y,handle.world.z},size.x,size.y,anchor))
        {close_popup(runtime);return false;}
        const float scale=std::max(.7f,ImGui::GetFontSize()/16.0f),padding=42*scale;
        float left=anchor[0],right=left,top=anchor[1],bottom=top;
        for(const auto point:handle.limb)
        {
            std::array<float,2> screen{};
            if(!native_photo_projection::project(projection,{point.x,point.y,point.z},size.x,size.y,screen))continue;
            left=std::min(left,screen[0]);right=std::max(right,screen[0]);top=std::min(top,screen[1]);bottom=std::max(bottom,screen[1]);
        }
        std::array<popup_layout::Rect,2> protected_areas{{{left-padding,top-padding,right-left+2*padding,bottom-top+2*padding},{}}};
        if(panel_frame_==ImGui::GetFrameCount())protected_areas[1]={panel_position_.x-8,panel_position_.y-8,panel_size_.x+16,panel_size_.y+16};
        const popup_layout::Rect viewport{8,8,size.x-16,size.y-16};
        // Let ImGui finish a title/edge drag before automatic avoidance can
        // reposition anything. After a manual move/resize, retain that choice.
        const bool keep=popup_rect_&&(popup_manual_||ImGui::IsMouseDown(ImGuiMouseButton_Left));
        const auto placed=keep?popup_layout::keep_visible(viewport,*popup_rect_):
            popup_layout::place(viewport,protected_areas,anchor[0],anchor[1],scale,popup_rect_);
        if(!placed)
        {
            // A fully zoomed limb can occupy the viewport. Never overlay it
            // just to show a panel; the main editor remains available.
            ImGui::SetTooltip("No clear space beside %s. Zoom out slightly to show its sliders.",handle.name);
            if(position_drag_){runtime.finish_editor_drag(position_drag_,true);position_drag_={};}
            finish_parameter_edit(runtime,true);return false;
        }
        if(!popup_rect_||!popup_layout::same(*placed,*popup_rect_))
        {ImGui::SetNextWindowPos({placed->x,placed->y});ImGui::SetNextWindowSize({placed->width,placed->height});}
        ImGui::SetNextWindowSizeConstraints({std::min(220*scale,viewport.width),std::min(160*scale,viewport.height)},
            {viewport.width,viewport.height});
        bool open=true;bool hovered=false;
        char title[128];std::snprintf(title,sizeof(title),"%s###chloe_joint_adjustment",handle.name);
        const bool visible=ImGui::Begin(title,&open,ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoSavedSettings);
        const auto actual_position=reshade_imgui_abi::window_position(),actual_size=reshade_imgui_abi::window_size();
        const popup_layout::Rect actual{actual_position.x,actual_position.y,actual_size.x,actual_size.y};
        if(popup_layout::valid(actual))
        {
            if(popup_rect_&&!popup_layout::same(actual,*placed)&&ImGui::IsMouseDown(ImGuiMouseButton_Left))popup_manual_=true;
            popup_rect_=actual;
        }
        if(visible)
        {
            hovered=ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows);
            if(hovered)pointer_owned_.store(true,std::memory_order_release);
            bool locked=handle.locked;ImGui::BeginDisabled(state.dragging);
            if(ImGui::Checkbox("Lock point in place",&locked))runtime.set_editor_pin(runtime.editor_snapshot().token(),handle.id,locked);
            ImGui::EndDisabled();
            if(handle.id==Handle::left_foot||handle.id==Handle::right_foot)
            {
                const auto &leg=rig::leg_groups[handle.id==Handle::right_foot?1:0];
                ImGui::BeginDisabled(state.dragging);
                if(ImGui::RadioButton("Ankle",popup_input_==leg.inputs[2]))popup_input_=leg.inputs[2];
                ImGui::SameLine();if(ImGui::RadioButton("Toes",popup_input_==leg.inputs[3]))popup_input_=leg.inputs[3];
                ImGui::EndDisabled();
                draw_position(runtime,state,handle);
            }
            else if(static_cast<unsigned>(handle.id)>=limb_handle_count&&static_cast<unsigned>(handle.id)<tip_handle_end)
            {
                const auto &group=rig::finger_groups[static_cast<unsigned>(handle.id)-limb_handle_count];
                ImGui::BeginDisabled(state.dragging);
                for(unsigned i=0;i<group.count;++i)
                {
                    if(i)ImGui::SameLine();
                    if(ImGui::RadioButton(group.joint_labels[i],popup_input_==group.inputs[i]))popup_input_=group.inputs[i];
                }
                ImGui::EndDisabled();
            }
            draw_joint_limits(runtime,runtime.editor_snapshot(),popup_input_);
            draw_rotation(runtime,runtime.editor_snapshot(),popup_input_,"nearby_joint");
            const auto current=runtime.editor_snapshot();
            if(current.edit_status!=EditStatus::okay)ImGui::TextWrapped("%s",edit_status_text(current.edit_status));
            ImGui::TextWrapped("Drag the title bar to move this window; drag its edges or lower-right corner to resize. Ctrl+Z undoes one complete pose edit.");
        }
        ImGui::End();
        if(!open){finish_parameter_edit(runtime,false);close_popup(runtime);}
        return hovered;
    }
    void draw_position(body_pose::Runtime &runtime,const Snapshot &state,const HandleView &handle)
    {
        ImGui::TextUnformatted("Fine foot position (millimetres)");
        ImGui::TextWrapped("Offsets from where this panel opened. Joint reach and point locks still apply.");
        const auto delta=subtract(handle.world,popup_position_origin_)*1000.0f;
        const std::array<float,3> values{delta.x,delta.y,delta.z};
        const std::array<const char *,3> labels{"X","Y (up/down)","Z"};
        for(unsigned axis=0;axis<3;++axis)
        {
            ImGui::PushID(static_cast<int>(axis));ImGui::TextUnformatted(labels[axis]);
            for(unsigned widget=0;widget<2;++widget)
            {
                const char *label=widget?"mm##value":"##position";const auto id=ImGui::GetID(label);
                const bool own=position_drag_&&position_widget_==id;
                ImGui::BeginDisabled(handle.locked||(state.dragging&&!own));
                float value=values[axis];ImGui::SetNextItemWidth(-1);
                const bool changed=widget?ImGui::InputFloat(label,&value,0,0,"%.2f"):
                    ImGui::SliderFloat(label,&value,std::min(-100.0f,value),std::max(100.0f,value),"%.2f mm",ImGuiSliderFlags_AlwaysClamp);
                if(ImGui::IsItemActivated()&&!position_drag_)
                {position_drag_=runtime.begin_editor_drag(handle.id,runtime.editor_snapshot().token());position_widget_=id;}
                if(position_drag_&&position_widget_==id)
                {
                    if(changed)
                    {
                        auto edited=values;edited[axis]=value;
                        runtime.update_editor_drag(position_drag_,popup_position_origin_+Vec3{edited[0],edited[1],edited[2]}*.001f);
                    }
                    if(ImGui::IsItemDeactivated())
                    {runtime.finish_editor_drag(position_drag_,false);position_drag_={};position_widget_=0;}
                }
                ImGui::EndDisabled();
            }
            ImGui::PopID();
        }
    }
    void draw_joint_limits(body_pose::Runtime &runtime,const Snapshot &state,std::uint16_t input)
    {
        const auto current=runtime.editor_joint_limits(input);
        if(!current)return;
        if(limit_session_!=state.session||limit_input_!=input)
        {limit_session_=state.session;limit_input_=input;limit_draft_=*current;limit_error_=false;}
        ImGui::BeginDisabled(state.dragging);
        bool enabled=state.use_joint_limits&&current->enabled;
        if(ImGui::Checkbox("Limit this body part",&enabled))
        {
            limit_error_=!runtime.set_editor_joint_limit_enabled(runtime.editor_snapshot().token(),input,enabled);
            if(const auto updated=runtime.editor_joint_limits(input))limit_draft_.enabled=updated->enabled;
        }
        else limit_draft_.enabled=current->enabled;
        bool changed=false;
        if(ImGui::TreeNode("Customize limits for this part"))
        {
            const auto *source=joint_rotation::control(input);
            for(unsigned axis=0;axis<3;++axis)
            {
                ImGui::PushID(static_cast<int>(axis));
                ImGui::TextUnformatted(source->axes[axis].label);
                auto &range=limit_draft_.axes[axis];
                changed=ImGui::Checkbox("Limit this axis",&range.enabled)||changed;
                ImGui::SetNextItemWidth(120);changed=ImGui::InputFloat("Minimum",&range.minimum,0,0,"%.2f")||changed;
                ImGui::SameLine();ImGui::SetNextItemWidth(120);changed=ImGui::InputFloat("Maximum",&range.maximum,0,0,"%.2f")||changed;
                ImGui::PopID();
            }
            if(ImGui::Button("Reset limits for this part"))
            {limit_draft_=LimitProfile::defaults(*source);changed=true;}
            ImGui::TextWrapped("Degrees. These settings apply to this part during sliders and dragging. They reset when you select another pose; changing them keeps the current pose.");
            ImGui::TreePop();
        }
        if(changed)limit_error_=!runtime.set_editor_joint_limits(runtime.editor_snapshot().token(),input,limit_draft_);
        if(limit_error_)ImGui::TextWrapped("Limits were not applied. Use finite values from -360000 to 360000 degrees, with minimum no greater than maximum.");
        if(!state.use_joint_limits)ImGui::TextWrapped("The global limits switch is off. This part's settings will apply when you enable it.");
        ImGui::EndDisabled();
    }
    void draw_rotation(body_pose::Runtime &runtime,const Snapshot &state,std::uint16_t input,const char *id)
    {
        ImGui::PushID(id);
        const auto found=std::find(rig::control_inputs.begin(),rig::control_inputs.end(),input);
        if (found==rig::control_inputs.end()){ImGui::PopID();return;}
        auto control=rig::rotation_controls[found-rig::control_inputs.begin()];
        LimitProfile profile;
        if(const auto limits=runtime.editor_joint_limits(input);limits&&profile.set(input,*limits))control=*profile.control(input);
        const auto current=runtime.editor_rotation_view(input);
        if (!control.supported)
            ImGui::TextWrapped("This helper follows its parent joint; select the wrist, ankle or toes to adjust it.");
        ImGui::BeginDisabled(!state.available || !control.supported || !current.available);
        for (unsigned axis=0;axis<3;++axis)
        {
            const auto &limit=control.axes[axis];
            if (!limit.visible && state.use_joint_limits)continue;
            ImGui::PushID(static_cast<int>(axis));
            if(limit.clamped)ImGui::Text("%s | limits %.1f to %.1f degrees%s",limit.label,limit.minimum,limit.maximum,
                state.use_joint_limits?"":" (off)");
            else ImGui::Text("%s | no anatomical limit",limit.label);
            const bool locked=state.use_joint_limits&&limit.clamped&&limit.minimum==limit.maximum;
            for(unsigned widget=0;widget<2;++widget)
            {
                const char *label=widget?"Degrees##number":"##angle";
                const auto widget_id=ImGui::GetID(label);
                const bool own=parameter_drag_&&parameter_widget_==widget_id;
                ImGui::BeginDisabled(locked || ((state.dragging||parameter_drag_)&&!own));
                float value=current.degrees[axis];
                bool changed;
                if(widget) {ImGui::SetNextItemWidth(130);changed=ImGui::InputFloat(label,&value,0,0,"%.2f");}
                else
                {
                    const float low=state.use_joint_limits&&limit.clamped?limit.minimum:-180.0f;
                    const float high=state.use_joint_limits&&limit.clamped?limit.maximum:180.0f;
                    ImGui::SetNextItemWidth(-1);
                    changed=ImGui::SliderFloat(label,&value,std::min(low,value),std::max(high,value),"%.2f degrees",ImGuiSliderFlags_AlwaysClamp);
                }
                if(ImGui::IsItemActivated()&&!parameter_drag_)
                {parameter_drag_=runtime.begin_editor_rotation(runtime.editor_snapshot().token(),input,axis);parameter_widget_=widget_id;}
                if(parameter_drag_&&parameter_widget_==widget_id)
                {
                    parameter_frame_=ImGui::GetFrameCount();
                    if(changed)runtime.update_editor_rotation(parameter_drag_,value);
                    if(ImGui::IsItemDeactivated())finish_parameter_edit(runtime,false);
                }
                ImGui::EndDisabled();
            }
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        draw_scale(runtime,input);
        ImGui::PopID();
    }
    void draw_scale(body_pose::Runtime &runtime,std::uint16_t input)
    {
        if(!scalable_input(input))return;
        const auto current=runtime.editor_scale_view(input);
        const auto state=runtime.editor_snapshot();
        ImGui::Separator();ImGui::TextUnformatted("Scale adjustment | 0% = original size");
        ImGui::Text("Range: %+.2f to %+.2f %%",current.minimum_percent,current.maximum_percent);
        ImGui::BeginDisabled(!current.available);
        for(unsigned widget=0;widget<2;++widget)
        {
            const char *label=widget?"Percent##scale_number":"##scale_slider";
            const auto widget_id=ImGui::GetID(label);
            const bool own=parameter_drag_&&parameter_widget_==widget_id;
            ImGui::BeginDisabled((state.dragging||parameter_drag_)&&!own);
            float value=current.percent;bool changed=false;
            if(widget){ImGui::SetNextItemWidth(130);changed=ImGui::InputFloat(label,&value,0,0,"%+.2f");}
            else
            {
                ImGui::SetNextItemWidth(-1);
                changed=ImGui::SliderFloat(label,&value,std::min(-50.0f,value),std::max(100.0f,value),"%+.2f %%",ImGuiSliderFlags_AlwaysClamp);
            }
            if(ImGui::IsItemActivated()&&!parameter_drag_)
            {parameter_drag_=runtime.begin_editor_scale(runtime.editor_snapshot().token(),input);parameter_widget_=widget_id;}
            if(parameter_drag_&&parameter_widget_==widget_id)
            {
                parameter_frame_=ImGui::GetFrameCount();
                if(changed&&!runtime.update_editor_scale(parameter_drag_,value))
                    status_="Use a value within the displayed range. Unlock this point if its position prevents resizing.";
                if(ImGui::IsItemDeactivated())finish_parameter_edit(runtime,false);
            }
            ImGui::EndDisabled();
        }
        ImGui::BeginDisabled(state.dragging||static_cast<bool>(parameter_drag_));
        if(ImGui::Button("Reset scale to 0%"))
        {
            const auto edit=runtime.begin_editor_scale(runtime.editor_snapshot().token(),input);
            if(edit)
            {
                const bool okay=runtime.update_editor_scale(edit,0);
                runtime.finish_editor_drag(edit,!okay);
                if(!okay)status_="Unlock this point before resetting its scale.";
            }
        }
        if(ImGui::Button("Match other breast to this"))
        {
            const bool okay=runtime.match_other_editor_scale(runtime.editor_snapshot().token(),input);
            status_=okay?"Both breasts now use the same size adjustment.":
                "The other breast could not resize. Check its point lock and scale range.";
        }
        if(ImGui::IsItemHovered())ImGui::SetTooltip("Copy this size adjustment to the other side. Ctrl+Z undoes the match.");
        ImGui::EndDisabled();ImGui::EndDisabled();
        draw_retained_scale(runtime);
    }
    void draw_retained_scale(body_pose::Runtime &runtime)
    {
        ImGui::PushID("retained_breast_scale");
        auto setting=runtime.retained_scale();
        const auto state=runtime.editor_snapshot();
        bool enabled=setting.enabled;
        ImGui::BeginDisabled(!enabled&&(!state.available||state.dragging));
        if(ImGui::Checkbox("Preserve breast scale for gameplay and cutscenes",&enabled))
            runtime.retain_editor_scale(enabled);
        ImGui::EndDisabled();
        setting=runtime.retained_scale();
        if(setting.enabled)
        {
            ImGui::Text("Retained size: left %+.2f%% | right %+.2f%%",
                (setting.factors[0]-1)*100,(setting.factors[1]-1)*100);
            if(ImGui::Button("Clear retained breast scale"))runtime.retain_editor_scale(false);
            ImGui::TextWrapped("Kept during this game session. Committed scale edits and scale undo update it. Clearing restores native playback size; the current frozen pose keeps its own scale until you reset it.");
        }
        ImGui::PopID();
    }
    void finish_parameter_edit(body_pose::Runtime &runtime,bool cancel_edit)
    {if(parameter_drag_)runtime.finish_editor_drag(parameter_drag_,cancel_edit);parameter_drag_={};parameter_widget_=0;}
    void report(const StoreResult &result,const char *success){status_=result ? success : result.message;}
    void queue_thumbnail(std::uint64_t id,body_pose::Runtime &runtime)
    {
        cancel_thumbnail();const auto body=runtime.snapshot();const auto editor=runtime.editor_snapshot();
        thumbnail_id_=id;thumbnail_epoch_=body.epoch;thumbnail_selection_=body.selected;thumbnail_revision_=editor.revision;
    }
    void finish_loading(body_pose::Runtime &runtime)
    {
        export_job_.poll();
        if(capture_request_)
        {
            const auto captured=runtime.game_pose_capture();
            const auto body=runtime.snapshot();
            if(captured.request!=capture_request_||captured.epoch!=capture_epoch_||!body.frozen||body.epoch!=capture_epoch_)
            {status_="The scene changed before the pose was saved. Try again while frozen.";capture_request_=0;}
            else if(captured.state==native_body::CaptureState::complete)
            {
                Record record;record.source=native_key_;record.name=capture_name_;record.custom=true;record.owned=captured.joints;
                record.supplemental=captured.rotations;record.supplemental_scale=captured.scales;
                const auto result=store_.save_custom(record);report(result,"Current game pose saved.");
                capture_request_=0;
                if(result){queue_thumbnail(result.id,runtime);managed_id_=result.id;new_name_[0]=0;start_export(result.id);}
            }
            else if((captured.state!=native_body::CaptureState::queued&&captured.state!=native_body::CaptureState::collecting)||GetTickCount64()>capture_deadline_)
            {status_="The body and fingers did not complete one verified frozen frame. No pose was saved; try again.";capture_request_=0;}
        }
        if (!awaiting_load_)return;
        const auto state=runtime.user_pose_state();
        if (state==body_pose::Runtime::UserPoseState::queued)return;
        awaiting_load_=false;pending_selection_=false;
        if (state==body_pose::Runtime::UserPoseState::applied)status_="Saved pose loaded.";
        else
        {
            active_custom_=0;
            status_=state==body_pose::Runtime::UserPoseState::rejected
                ? "Saved changes were rejected. The original pose remains; check the saved file and its source version."
                : "The pose session changed before loading. Select the saved pose again.";
        }
    }
    static void copy_name(char (&buffer)[161],const std::string &name)
    {std::snprintf(buffer,sizeof(buffer),"%s",name.c_str());}
    int source_index(const SourceKey &key) const
    {if(key==native_key_)return native_body::pose_index;
     const auto found=std::find(keys_.begin(),keys_.end(),key);return found==keys_.end() ? -1 : static_cast<int>(found-keys_.begin());}
    void start_export(std::uint64_t id)
    {
        if(!export_available_)return;
        const auto saved=store_.find(id);std::string fingerprint;
        if(!saved||saved->record.source!=native_key_||!native_body::export_identity(*saved,fingerprint))
        {status_="The saved game pose could not be verified for export.";return;}
        if(export_job_.busy())
        {status_="Pose saved in game. Finish the current export, then export this revision from Manage saved poses.";return;}
        export_job_.start(store_path_.parent_path()/L"UnchartedPhotoModeFix.DazExport.ini",store_path_,id,fingerprint,true);
    }
    void synchronize_selection(std::uint32_t epoch,int source)
    {
        if (pending_selection_ && epoch==active_epoch_ && source!=active_source_)return;
        pending_selection_=false;
        if(epoch!=active_epoch_ || source!=active_source_){active_custom_=0;active_epoch_=epoch;active_source_=source;}
    }
};
}
