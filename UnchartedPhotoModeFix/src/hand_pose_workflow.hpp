#pragma once
#include "native_body_capture.hpp"

namespace hand_poses
{
// The same coordinator is used by the UI and by lifecycle tests. Runtime owns
// all native work. A gesture is committed only after BOTH captured segments
// were consumed in the same frozen scene and the editor still owns that pose.
class Workflow
{
public:
    bool busy() const {return capture_||serial_;}
    const std::string &status() const {return status_;}
    template<class Runtime> void cancel(Runtime &runtime)
    {
        if(serial_)runtime.cancel_user_pose(serial_);
        capture_=serial_=0;
    }
    template<class Runtime> void start(Runtime &runtime,Side side,std::size_t preset,std::uint64_t now)
    {
        if(busy())return;
        const auto body=runtime.snapshot();const auto editor=runtime.editor_status();
        if(!body.installed||!body.frozen||editor.dragging||static_cast<unsigned>(side)>2||preset>=presets.size())
        {status_="Pause Photo Mode before applying a hand pose.";return;}
        if(editor.available){apply(runtime,editor.token(),side,preset);return;}
        if(body.selected>=0||!runtime.request_game_pose_capture(body.epoch))
        {status_="Wait for the frozen pose to finish loading, then try again.";return;}
        const auto captured=runtime.game_pose_capture();
        capture_=captured.request;epoch_=body.epoch;side_=side;preset_=preset;deadline_=now+3000;
        status_="Keeping the current body pose and applying the hand shape...";
    }
    template<class Runtime> void tick(Runtime &runtime,std::uint64_t now)
    {
        if(!busy())return;
        const auto body=runtime.snapshot();
        if(!body.installed||!body.frozen||body.epoch!=epoch_||now>=deadline_)
        {cancel(runtime);status_="The frozen scene changed or timed out. Choose the hand pose again.";return;}
        if(capture_)
        {
            const auto captured=runtime.game_pose_capture();
            if(body.selected>=0||captured.request!=capture_||captured.epoch!=epoch_)
            {cancel(runtime);status_="The selected pose changed. Choose the hand pose again.";return;}
            if(captured.state==native_body::CaptureState::queued||captured.state==native_body::CaptureState::collecting)return;
            capture_=0;
            if(captured.state!=native_body::CaptureState::complete||captured.segments!=5)
            {status_="The game could not capture a complete frozen pose. Try again.";return;}
            pose_editor::Record record;
            if(!pose_editor::make_source_key(native_body::source_id,native_body::source,record.source))
            {status_="The native pose reference is unavailable.";return;}
            record.name="Current pose";record.custom=true;record.owned=captured.joints;
            record.supplemental=captured.rotations;record.supplemental_scale=captured.scales;
            const pose_editor::CommandToken expected{{epoch_,-1},0};
            if(!runtime.request_user_pose(native_body::pose_index,record,epoch_,deadline_,&serial_,&expected))
            {serial_=0;status_="The pose session changed. Try again while paused.";return;}
        }
        const auto receipt=runtime.user_pose_receipt();
        if(receipt.serial!=serial_||receipt.state==Runtime::UserPoseState::rejected||receipt.state==Runtime::UserPoseState::none)
        {cancel(runtime);status_="The captured pose was interrupted. Choose the hand pose again.";return;}
        if(receipt.state==Runtime::UserPoseState::queued||(receipt.segments&5)!=5)return;
        const auto editor=runtime.editor_status();serial_=0;
        if(!editor.available||editor.session.epoch!=epoch_||editor.session.pose!=native_body::pose_index||editor.revision!=receipt.revision)
        {status_="The pose changed before the hand edit. Choose it again.";return;}
        apply(runtime,editor.token(),side_,preset_);
    }
    template<class Runtime> void reset(Runtime &runtime,Side side,std::size_t preset)
    {
        if(busy())return;
        if(all_selected_locked(runtime.editor_status(),side))
        {status_="Unlock the selected hand shape before changing it.";return;}
        status_=runtime.apply_hand_pose(runtime.editor_status().token(),side,preset,true)
            ?"Unlocked selected hands restored to the starting pose.":"The pose changed or a locked point prevents this edit.";
    }
private:
    static bool all_selected_locked(const pose_editor::StatusSnapshot &editor,Side side)
    {
        for(unsigned hand=0;hand<2;++hand)if(selected(side,hand)&&!editor.hand_locked[hand])return false;
        return true;
    }
    template<class Runtime> void apply(Runtime &runtime,pose_editor::CommandToken token,Side side,std::size_t preset)
    {
        const auto editor=runtime.editor_status();
        if(all_selected_locked(editor,side)){status_="Unlock the selected hand shape before changing it.";return;}
        if(runtime.apply_hand_pose(token,side,preset))status_=std::string(presets[preset].label)+
            ((editor.hand_locked[0]||editor.hand_locked[1])?" applied to unlocked selected hands.":" applied.");
        else
        {
            status_=pose_editor::edit_status_text(runtime.editor_status().edit_status);
            if(status_.empty())status_="The pose is unavailable or changed. Choose the hand pose again.";
        }
    }
    Side side_=Side::both;
    std::size_t preset_=0;
    std::uint32_t epoch_=0;
    std::uint64_t capture_=0,serial_=0,deadline_=0;
    std::string status_;
};
}
