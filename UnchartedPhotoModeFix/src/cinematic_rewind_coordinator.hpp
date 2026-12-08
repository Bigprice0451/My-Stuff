#pragma once
#include "cinematic_rewind_input.hpp"
#include "native_cinematic_rewind.hpp"
#include "native_photo_callback.hpp"
#include <atomic>

namespace cinematic_rewind
{
using SeekRequest=native_cinematic_rewind::SeekRequest;
enum class AttachmentState { pending, ready, failed };
struct Attachments
{
    void *context=nullptr;
    // Root's arm wrapper snapshots the owner, releases placement and frozen
    // overrides in their established order, then arms exact native provenance.
    bool (*arm)(void *,const SeekRequest &)=nullptr;
    AttachmentState (*poll)(void *,const SeekRequest &)=nullptr;
    void (*cancel)(void *,std::uint64_t epoch,std::uint64_t serial)=nullptr;
};
struct Input
{
    std::uint64_t epoch=0;
    double now=0;
    bool active=false,reverse_controls_allowed=false,tab_down=false,space_down=false;
    bool playing=false,frozen=false;
};
struct Directive
{
    bool pause_requested=false,allow_space_toggle=true;
};

// This component owns input policy, not simulation clocks. Root passes its two
// directives to the existing Photo pause owner. before_resume drains work;
// commit_resume restores audio only at that owner's final clock commit point.
// UI rendering reads Runtime's copied status.
class Coordinator
{
public:
    bool bind(native_cinematic_rewind::Runtime &runtime,Attachments attachments)
    {
        if(runtime_)return runtime_==&runtime&&attachments.context==attachments_.context&&
            attachments.arm==attachments_.arm&&attachments.poll==attachments_.poll&&attachments.cancel==attachments_.cancel;
        if(!attachments.arm||!attachments.poll||!attachments.cancel||
           runtime.snapshot().status==native_cinematic_rewind::Status::unavailable)return false;
        runtime_=&runtime;attachments_=attachments;
        runtime.set_before_queue(&before_queue,this);return true;
    }

    Directive update(const Input &input)
    {
        if(!runtime_)return {};
        if(!accept_callback())return {false,false};
        runtime_->maintenance();
        const auto previous_epoch=epoch_.exchange(input.epoch);
        if(previous_epoch!=input.epoch||(was_active_&&!input.active))
        {
            policy_.invalidate();
            const auto state=runtime_->snapshot();
            runtime_->cancel(state.photo_epoch,true);
        }
        was_active_=input.active;
        const auto state=settle_attachments();
        const bool pending=state.pending||state.waiting_attachments||state.recovery_required||state.pending_audio_cleanup;
        const bool can_reverse=state.photo_epoch==input.epoch&&state.scene.indirect&&state.actors&&
            !state.recovery_required&&state.status!=native_cinematic_rewind::Status::lower_bound;
        const auto action=policy_.update({input.epoch,input.now,input.active,input.reverse_controls_allowed,
            input.tab_down,input.space_down,input.playing,input.frozen,can_reverse,pending,
            state.status==native_cinematic_rewind::Status::failed});
        if(action.cancel)runtime_->cancel(state.photo_epoch,false);
        if(action.seek_seconds>0)runtime_->seek_backward(input.epoch,action.seek_seconds);
        // Only a request/cancel can create more work on this thread. Native
        // completion after the copied observation is handled next update.
        if(action.cancel||action.seek_seconds>0)settle_attachments();
        return {action.pause,action.allow_space};
    }

    // Cancellable preparation, before the host releases frozen overrides.
    // It must not restart audio or clear an audio-restoration obligation: a
    // later body barrier, input revision or native clock check may still abort.
    bool before_resume()
    {
        if(!runtime_)return true;
        if(!accept_callback())return false;
        policy_.invalidate();
        const auto state=runtime_->snapshot();
        const bool drained=runtime_->cancel(state.photo_epoch,false);
        const auto settled=settle_attachments();
        return drained&&!settled.pending&&!settled.waiting_attachments;
    }

    // Host calls inside the final native Action, after every consumer barrier
    // and state/clock revalidation, immediately before its first clock write.
    // begin_playback only reads the scene and runs synchronous audio wrappers;
    // it refuses pending/submitting/attachment work and never waits on jobs.
    bool commit_resume()
    {
        if(!runtime_)return true;
        if(!accept_callback())return false;
        return runtime_->begin_playback(epoch_.load());
    }

    bool prepare_exit(bool normal)
    {
        if(!runtime_)return true;
        const bool owner=accept_callback();
        if(owner)policy_.invalidate();
        const auto state=runtime_->snapshot();
        const bool drained=runtime_->cancel(state.photo_epoch,true);
        // Forced initialization/shutdown may run on another native worker. An
        // authorized exit scope may use that worker's own validated native TLS;
        // unscoped/contended teardown still cancels without invoking audio.
        // Root's existing exit-release callback supplies all override barriers.
        bool prepared=false;
        if(owner)
        {
            const auto settled=settle_attachments();
            prepared=drained&&!settled.pending&&!settled.waiting_attachments;
        }
        return !normal||prepared;
    }

    // The exit guard calls this only after its release barriers and final
    // authorization, under a short Action. Success is an unconditional handoff
    // to native exit; that Action must end before original teardown can wait.
    bool commit_exit(bool normal)
    {
        if(!runtime_)return true;
        if(!accept_callback())return !normal;
        const bool restored=runtime_->begin_playback(epoch_.load());
        return !normal||restored;
    }

    // The common native exit has returned and cleared PhotoActive before this
    // runs. Normal exit has already restored audio; forced exit may leave a live
    // recovery Plan. Never silently discard that still-owned native lifetime.
    void after_exit(bool)
    {
        if(!runtime_)return;
        const bool owner=accept_callback();
        if(owner)
        {
            policy_.invalidate();
            cancel_attachment_arm();
        }
        runtime_->abandon_after_forced_exit(runtime_->snapshot().photo_epoch);
        if(owner)runtime_->maintenance();
    }

private:
    friend struct CoordinatorTestAccess;
    bool authorized_callback()const{return native_photo_callback::authorized();}
    bool accept_callback()
    {
        if(!native_photo_callback::authorized())return false;
        owner_thread_.store(GetCurrentThreadId());return true;
    }
    static bool before_queue(void *self,const SeekRequest &request)
    {
        auto &coordinator=*static_cast<Coordinator*>(self);
        if(!coordinator.authorized_callback()||request.photo_epoch!=coordinator.epoch_.load())return false;
        coordinator.cancel_attachment_arm();
        if(!coordinator.attachments_.arm(coordinator.attachments_.context,request))return false;
        coordinator.arm_epoch_=request.photo_epoch;coordinator.arm_serial_=request.serial;
        return true;
    }
    void cancel_attachment_arm()
    {
        if(arm_serial_)attachments_.cancel(attachments_.context,arm_epoch_,arm_serial_);
        arm_epoch_=arm_serial_=0;
    }
    native_cinematic_rewind::Snapshot settle_attachments()
    {
        const auto state=runtime_->snapshot();
        // Most updates have neither an attachment arm nor a completed seek.
        // Reuse this small status copy; do not take a second gate or build the
        // 64-actor request unless an attachment acknowledgment is outstanding.
        if(state.waiting_attachments)
        {
            const auto request=runtime_->completed_seek();
            if(!request)return runtime_->snapshot();
            if(request->photo_epoch!=arm_epoch_||request->serial!=arm_serial_)
            {runtime_->acknowledge_attachments(request->photo_epoch,request->serial,false);return runtime_->snapshot();}
            const auto status=attachments_.poll(attachments_.context,*request);
            if(status==AttachmentState::ready)
                runtime_->acknowledge_attachments(request->photo_epoch,request->serial,true);
            else if(status==AttachmentState::failed)
                runtime_->acknowledge_attachments(request->photo_epoch,request->serial,false);
            return runtime_->snapshot();
        }
        // A preflight/category/cancellation rejection may have armed capture
        // but never mutated an actor. Retire only that uncommitted arm. A
        // committed or partly decoded seek must retain its recovery evidence.
        if(arm_serial_&&!state.pending&&!state.waiting_attachments&&
           !state.audio_restore_required&&!state.recovery_required)cancel_attachment_arm();
        return state;
    }
    native_cinematic_rewind::Runtime *runtime_=nullptr;
    Attachments attachments_{};
    cinematic_rewind_input::Policy policy_{};
    // Diagnostic last accepted worker, never a lifetime/authorization token.
    std::atomic<DWORD> owner_thread_{0};
    std::atomic<std::uint64_t> epoch_{0};
    std::uint64_t arm_epoch_=0,arm_serial_=0;
    bool was_active_=false;
};
}
