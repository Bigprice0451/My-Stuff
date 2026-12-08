#pragma once

#include "native_face_store.hpp"
#include "expression_pose_runtime.hpp"
#include "photo_thumbnail.hpp"
#include "photo_thumbnail_runtime.hpp"
#include "thumbnail_capture.hpp"
#include "native_face_thumbnail_guard.hpp"
#include "native_face_export_job.hpp"
#include "native_face_export_identity.hpp"
#include "pose_preview_ui.hpp"
#include <shellapi.h>
#include <chrono>

namespace native_face
{
// ReShade-thread UI/storage only. Animation callbacks publish copied captures;
// they never access names, image buffers, files or ImGui.
class Panel
{
public:
    void initialize(const std::filesystem::path &path)
    {
        store_path_=path;
        std::error_code export_error;
        export_available_=std::filesystem::is_regular_file(path.parent_path()/L"UnchartedPhotoModeFix.DazExport.ini",export_error);
        const auto result=store_.load(store_path_);if(!result)message_=result.message;
    }
    bool pending() const {return pending_;}
    void cancel()
    {if(pending_)message_="Capture cancelled because the display changed.";pending_=false;thumbnail_job_.cancel();}

    std::optional<std::string> selected_name(std::uint64_t id) const
    {return store_.display_name(id);}

    // The Original Game Expressions combo owns both built-in and captured
    // choices. Read the authoritative store directly so saves, renames and
    // deletions appear on the next draw without a second picker or cache.
    void draw_choices(reshade::api::effect_runtime *display,pose_preview::Panel &previews,
                      expression_pose::Runtime &runtime,void(*before_selection)())
    {
        if(store_.entries().empty())return;
        const auto expression=runtime.snapshot();
        ImGui::Separator();
        ImGui::TextDisabled("Saved captures");
        ImGui::PushID("saved_game_expressions");
        for(const auto &face:store_.entries())
        {
            ImGui::PushID(static_cast<int>(face.id));
            const bool selected=face.id==expression.native_saved_id;
            if(ImGui::Selectable(face.name.c_str(),selected))
            {
                if(before_selection)before_selection();
                const auto current=runtime.snapshot();
                ReplayValidation validation;
                if(runtime.request_native_face(face.recipe,face.id,current.epoch,&validation,face.name))
                    message_="Loading the saved expression...";
                else message_=validation ? "The frozen face changed. Select the expression again." :
                    replay_validation_message(validation);
            }
            if(selected)ImGui::SetItemDefaultFocus();
            preview(display,previews,face);
            ImGui::PopID();
        }
        ImGui::PopID();
    }

    void preview_selected(reshade::api::effect_runtime *display,pose_preview::Panel &previews,std::uint64_t id)
    {for(const auto &face:store_.entries())if(face.id==id){preview(display,previews,face);break;}}

    void draw(reshade::api::effect_runtime *display,pose_preview::Panel &previews,
              expression_pose::Runtime &runtime,const eye_gaze::Runtime &eyes,bool diagnostic_pending,
              bool native_choice_pending=false)
    {
        export_job_.poll();
        const auto expression=runtime.snapshot();
        const auto gaze=eyes.snapshot();
        ImGui::Separator();
        ImGui::TextUnformatted("Save a game expression");
        ImGui::TextWrapped("Your saved captures appear in Original Game Expressions above.");
        if(expression.replay_state==ReplayState::geometry_only)
            ImGui::TextWrapped("Saved facial movement is active. The scene still supplies skin wrinkles and shading.");
        else if(expression.replay_state==ReplayState::geometry_and_materials)
            ImGui::TextWrapped("Saved facial movement and wrinkle controls are active. Lighting still follows the scene.");
        else if(expression.replay_state==ReplayState::different_hierarchy || expression.replay_state==ReplayState::invalid_recipe)
            ImGui::TextWrapped("This saved expression does not match the current face and was not applied.");
        ImGui::TextWrapped("Freeze a game or cutscene expression, then name and save it. The camera briefly frames her face for a consistent thumbnail, then returns to your view.");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##native_face_name","Expression name",name_,sizeof(name_));
        const auto tongue=runtime.tongue_snapshot();
        const bool native=expression.selected<0 && !expression.native_saved_id && !gaze.enabled &&
            tongue::zero(tongue.controls.angles) && tongue.controls.extension_mm==0 && !tongue.editing;
        ImGui::BeginDisabled(!expression.frozen || !native || pending_ || diagnostic_pending || native_choice_pending || !store_.can_save());
        if(ImGui::Button("Save game expression and thumbnail"))
        {
            if(!camera_bookmarks::detail::valid_text(name_,160))message_="Enter a name for the expression.";
            else if(runtime.request_face_capture(expression.epoch))
            {
                pending_=true;pending_name_=name_;
                guard_={expression.epoch,gaze.epoch,runtime.face_capture_status().request_id,gaze.applied};
                deadline_=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                message_="Capturing the complete native face...";
            }
            else message_="The frozen face changed. Try saving again.";
        }
        ImGui::EndDisabled();
        if(!native)ImGui::TextWrapped("Reset the custom expression, tongue edits and camera gaze first to capture the game's original face. Tongue controls has its own preset saving.");
        if(ImGui::TreeNode("Manage saved expressions"))
        {
            const auto selected=store_.display_name(managed_);
            ImGui::SetNextItemWidth(-1);
            if(ImGui::BeginCombo("##manage_native_face",selected ? selected->c_str() : "Choose an expression"))
            {
                for(const auto &face:store_.entries())
                {
                    ImGui::PushID(static_cast<int>(face.id));
                    if(ImGui::Selectable(face.name.c_str(),face.id==managed_))
                    {managed_=face.id;std::snprintf(rename_,sizeof(rename_),"%s",face.name.c_str());}
                    preview(display,previews,face);
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::BeginDisabled(!selected || pending_ || !store_.can_save());
            ImGui::InputText("New name",rename_,sizeof(rename_));
            if(ImGui::Button("Rename expression"))report(store_.rename(managed_,rename_),"Saved expression renamed.");
            if(ImGui::Button("Delete saved expression"))
            {
                const auto result=store_.remove(managed_);report(result,"Saved expression removed. The previous store and thumbnail remain recoverable.");
                if(result)managed_=0;
            }
            ImGui::EndDisabled();
            ImGui::BeginDisabled(pending_);
            if(ImGui::Button("Reload saved expressions"))report(store_.load(store_path_),"Saved expressions reloaded.");
            ImGui::EndDisabled();
            ImGui::TextWrapped("Stored in UnchartedPhotoModeFix.Expressions.txt beside the mod. Thumbnails are separate PNG files.");
            ImGui::TreePop();
        }
        if(export_available_&&ImGui::TreeNode("Export saved expression"))
        {
            const auto exporting=store_.display_name(export_id_);
            ImGui::SetNextItemWidth(-1);
            if(ImGui::BeginCombo("##export_native_face",exporting ? exporting->c_str() : "Choose an expression to export"))
            {
                for(const auto &face:store_.entries())
                {
                    ImGui::PushID(static_cast<int>(face.id));
                    if(ImGui::Selectable(face.name.c_str(),face.id==export_id_))export_id_=face.id;
                    preview(display,previews,face);
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::BeginDisabled(!exporting || export_job_.busy() || pending_);
            if(ImGui::Button("Export expression"))
            {
                const auto selection=store_.find(export_id_);
                std::string expected;
                if(!selection||!export_identity(*selection,expected))message_="The selected expression could not be verified. Reload it and try again.";
                else export_job_.start(store_path_.parent_path()/L"UnchartedPhotoModeFix.DazExport.ini",store_path_,selection->id,expected);
            }
            ImGui::EndDisabled();
            ImGui::TextWrapped("Exports the saved expression through the configured external preset tool.");
            ImGui::TreePop();
        }
        if(!export_job_.message().empty())ImGui::TextWrapped("%s",export_job_.message().c_str());
        if(export_job_.state()==ExportJob::State::complete && ImGui::Button("Open exported expression folder"))
            open_export_path(export_job_.output());
        if(export_job_.has_details() && ImGui::Button("Open export details"))
            open_export_path(export_job_.details());
        if(!message_.empty())ImGui::TextWrapped("%s",message_.c_str());
    }

    // ReShade's overlay event occurs before it submits GUI drawing, and also
    // runs when the effect list is empty (finish_effects does not). Capture here
    // excludes ReShade and the pose markers without changing screenshot prefs.
    void capture_thumbnail(reshade::api::effect_runtime &display,reshade::api::color_space color,
                           expression_pose::Runtime &runtime,const eye_gaze::Runtime &eyes,
                           thumbnail_capture::Host &host,std::uint32_t body_epoch)
    {
        if(!pending_)return;
        try
        {
            const auto expression=runtime.snapshot();
            const auto capture=runtime.face_capture_status();
            if(!guard_.same_session(expression,eyes.snapshot()) || !guard_.matches_request(capture))
            {fail("Capture cancelled because the face or session changed.");return;}
            if(capture.state==State::queued || capture.state==State::collecting)
            {
                if(std::chrono::steady_clock::now()>=deadline_)fail("The native face did not finish updating before capture timed out. No expression was saved.");
                return;
            }
            if(!guard_.native_complete(capture))
            {
                char diagnostic[256]{};
                std::snprintf(diagnostic,sizeof(diagnostic),
                    "Photo Studio face save: state=%u groups=0x%02X required=0x%02X failure=%u segment=%u input=%u frame=0x%llX request=%llu.",
                    static_cast<unsigned>(capture.state),capture.segments,required_segments,static_cast<unsigned>(capture.failure),
                    capture.failure_segment,capture.failure_input,static_cast<unsigned long long>(capture.frame_key),
                    static_cast<unsigned long long>(capture.request_id));
                reshade::log::message(reshade::log::level::warning,diagnostic);
                fail(std::string(capture_failure_text(capture.failure))+" No expression was saved.");
                return;
            }
            const auto snapshot=runtime.face_capture_snapshot();
            if(!snapshot || !guard_.same_completed_capture(capture,snapshot->status))
            {fail("The captured face changed before saving.");return;}
            photo_thumbnail::Image image;
            const auto thumbnail_status=thumbnail_job_.step(host,display,color,body_epoch,thumbnail_camera::Kind::face,image);
            if(thumbnail_status==thumbnail_camera::Status::waiting)return;
            if(thumbnail_status==thumbnail_camera::Status::failed)
            {fail("The face camera could not capture a stable thumbnail. Your camera is restored; no expression was saved.");return;}
            // Revalidate after the GPU readback: a level/focus transition must not
            // pair an old recipe with an unrelated image.
            if(!guard_.same_session(runtime.snapshot(),eyes.snapshot()) ||
                !guard_.same_completed_capture(snapshot->status,runtime.face_capture_status()))
            {fail("The face session changed while capturing its thumbnail.");return;}
            FILETIME time{};GetSystemTimeAsFileTime(&time);
            const auto stamp=(std::uint64_t{time.dwHighDateTime}<<32)|time.dwLowDateTime;
            const auto filename="chloe-face-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(stamp)+".png";
            const auto path=store_.path().parent_path()/filename;
            photo_thumbnail::PendingPng thumbnail;
            if(!thumbnail.create(path,image)){fail("The thumbnail file could not be saved. No expression was saved.");return;}
            const auto result=store_.save_native(pending_name_,*snapshot,filename);
            if(!result)
            {
                message_=result.message;
                if(!thumbnail.rollback())message_+=" The unused thumbnail remains at "+filename+".";
            }
            else {thumbnail.commit();message_="Saved to Original Game Expressions: "+pending_name_+".";name_[0]=0;export_id_=result.id;}
            pending_=false;
        }
        catch(const std::exception &)
        {
            // PendingPng unwinds before this catch, including allocation or
            // filesystem exceptions. Do not let a UI capture terminate the game.
            pending_=false;thumbnail_job_.cancel();message_="Capture failed. Your camera is restored.";
        }
    }

private:
    void preview(reshade::api::effect_runtime *display,pose_preview::Panel &previews,const StoredFace &face)
    {
        // Store validation allows only a PNG basename; recheck at the file-use
        // boundary so an invalid future store entry cannot traverse directories.
        const auto path=!face.thumbnail.empty()&&storage_detail::valid_thumbnail(face.thumbnail)
            ? store_path_.parent_path()/face.thumbnail : std::filesystem::path{};
        previews.hover_image(display,path,face.name.c_str(),nullptr,"Captured in game when this expression was saved.");
    }
    Store store_;
    std::filesystem::path store_path_; // Retained even when the initial file is corrupt.
    std::string message_,pending_name_;
    char name_[161]{},rename_[161]{};
    bool pending_=false;
    ThumbnailGuard guard_{};
    thumbnail_capture::Job thumbnail_job_;
    ExportJob export_job_;
    bool export_available_=false;
    std::uint64_t managed_=0,export_id_=0;
    std::chrono::steady_clock::time_point deadline_{};
    void fail(std::string message){message_=std::move(message);pending_=false;thumbnail_job_.cancel();}
    void report(const StoreResult &result,const char *success){message_=result ? success : result.message;}
    void open_export_path(const std::filesystem::path &path)
    {
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            message_="Windows could not open the export. Its location is "+path.string();
    }
};
}
