#pragma once
#include "native_character_refresh.hpp"
#include "native_cinematic_receiver.hpp"
#include "native_cinematic_audio.hpp"
#include <algorithm>
#include <span>

namespace native_cinematic_rewind
{
enum class Status : std::uint8_t
{
    unavailable, idle, armed, queued, decoding, waiting_attachments, ready,
    lower_bound, cancelled, failed
};
enum class Failure : std::uint8_t
{
    none, unsupported_scene, changed_scene, not_frozen, sequence_boundary,
    unsupported_audio, busy, receiver, refresh, attachment, audio_resume
};
struct SeekRequest
{
    std::uint64_t photo_epoch=0,serial=0;
    float seconds=0;
    native_cinematic_scene::Handle scene{};
    std::uint32_t actor_count=0;
    std::array<native_character_refresh::Identity,native_character_refresh::maximum_cohort> actors{};
};
struct Snapshot
{
    Status status=Status::unavailable;
    Failure failure=Failure::none;
    std::uint64_t photo_epoch=0,serial=0,acknowledged_serial=0;
    native_cinematic_scene::Handle scene{};
    float lower_bound=0,current_time=0,target_time=0;
    bool pending=false,waiting_attachments=false,audio_restore_required=false,recovery_required=false;
    bool pending_audio_cleanup=false;
    std::uint32_t actors=0,receiver_attempted=0,receiver_applied=0;
    native_character_refresh::CohortCompletion completion{};
};

// Game-thread request/resume methods; refresh callbacks run on native workers.
// The one authoritative order is refresh service -> this client. No public
// method calls queue/cancel/pending while holding this client's gate. Native
// audio restoration occurs only in begin_playback, outside the service gate.
class Runtime
{
public:
    using BeforeQueue=bool (*)(void *,const SeekRequest &);
    bool initialize(std::uintptr_t base,std::size_t size,bool host_verified,
                    native_character_refresh::Runtime &refresh)
    {
        Guard guard(*this);
        if(ready_)return base_==base&&size_==size&&refresh_==&refresh&&host_verified;
        if(!refresh.installed()||!receiver_.initialize(base,size,host_verified)||!audio_runtime_.install(base,size))return false;
        base_=base;size_=size;refresh_=&refresh;ready_=true;state_.status=Status::idle;return true;
    }
    // Install before any request. A capture client may arm its exact cohort
    // tag here; returning false rejects the seek before any native mutation.
    void set_before_queue(BeforeQueue callback,void *client)
    {Guard guard(*this);if(!state_.pending&&!submitting_){before_queue_=callback;capture_client_=client;}}

    // Native Photo/update owning thread, including after Photo has exited.
    // Queue saturation can outlive a scene: cleanup retains only generation
    // checked sound IDs and never reopens that scene or touches its actors.
    bool maintenance()
    {
        Guard guard(*this);
        if(!ready_)return true;
        const bool cleaned=audio_runtime_.cleanup_pending();
        retire_after_exit();
        return cleaned;
    }

    // Final native before-resume check. Unsupported rewind does not block
    // ordinary Space in gameplay. Only an owned, already-mutated scene can
    // require restoration and veto playback. The caller has not released any
    // Photo pause contribution or body/expression ownership when this runs.
    bool begin_playback(std::uint64_t photo_epoch)
    {
        Guard guard(*this);
        if(!ready_)return true;
        retire_after_exit();
        if(state_.pending||submitting_||state_.waiting_attachments)return false;
        const auto current=read_scene();
        if(state_.recovery_required)
        {
            if(scene_retired())
            {clear_session();return true;}
            return fail(Failure::receiver);
        }
        if(state_.audio_restore_required)
        {
            if(!current||
               !native_cinematic_scene::same_lifetime(session_,*current))
            {
                // A scene destroyed by its native lifecycle must never be
                // resurrected from retained process pointers or sound plans.
                if(scene_retired())
                {clear_session();return true;}
                return fail(Failure::changed_scene);
            }
            if(!frozen_(base_))return fail(Failure::not_frozen);
            if(!audio_runtime_.restore_before_resume(
                std::span<const native_cinematic_audio::Plan>(audio_.data(),audio_count_),state_.current_time))
                return fail(Failure::audio_resume);
            state_.audio_restore_required=false;audio_count_=0;
        }
        if(!photo_epoch||!current)
        {clear_session();return true;}
        if(!armed_||state_.photo_epoch!=photo_epoch||
           !native_cinematic_scene::same_lifetime(session_,*current))
        {
            clear_session();session_=*current;armed_=true;
            state_.photo_epoch=photo_epoch;state_.scene=current->scenes[0].process_handle;
            state_.lower_bound=current->scenes[0].seconds;
        }
        session_=*current;state_.current_time=current->scenes[0].seconds;
        state_.actors=current->actors;state_.status=Status::armed;state_.failure=Failure::none;
        cancelled_=false;closing_=false;return true;
    }

    bool seek_backward(std::uint64_t photo_epoch,float seconds)
    {
        native_character_refresh::CohortTicket ticket{};
        SeekRequest request{};BeforeQueue before=nullptr;void *capture=nullptr;
        {
            Guard guard(*this);
            if(!ready_||!armed_||state_.photo_epoch!=photo_epoch||closing_||
               !std::isfinite(seconds)||seconds<=0||seconds>10)return false;
            if(state_.pending||submitting_||state_.waiting_attachments||state_.recovery_required)return false;
            if(!frozen_(base_))return fail(Failure::not_frozen);
            const auto current=read_scene();
            if(!current||!native_cinematic_scene::same_lifetime(session_,*current))return fail(Failure::changed_scene);
            const float target=std::max(state_.lower_bound,current->scenes[0].seconds-seconds);
            if(target>=current->scenes[0].seconds)
            {state_.status=Status::lower_bound;state_.current_time=current->scenes[0].seconds;return false;}
            if(!native_cinematic_scene::target_in_loaded_sequences(*current,target,reader_))
                return fail(Failure::sequence_boundary);
            if(!state_.audio_restore_required)
            {
                audio_count_=0;
                for(std::size_t i=0;i<current->links.count;++i)
                    if(!audio_runtime_.capture(current->scenes[i],audio_[i]))return fail(Failure::unsupported_audio);
                audio_count_=current->links.count;
            }
            else for(std::size_t i=0;i<audio_count_;++i)
                if(!audio_runtime_.same_context(audio_[i]))return fail(Failure::changed_scene);
            pending_scene_=*current;state_.target_time=target;state_.current_time=current->scenes[0].seconds;
            state_.serial=++next_serial_;state_.status=Status::queued;state_.failure=Failure::none;
            state_.pending=true;state_.completion={};state_.receiver_attempted=state_.receiver_applied=0;
            submitting_=true;cancelled_=false;committed_=false;
            ticket.client=this;ticket.epoch=photo_epoch;ticket.serial=state_.serial;
            ticket.validate=&validate_callback;ticket.commit=&commit_callback;ticket.after=&after_callback;
            for(std::size_t i=0;i<current->links.count;++i)
                for(std::size_t j=0;j<current->scenes[i].actor_count;++j)
                {
                    const auto &actor=current->scenes[i].actors[j];
                    ticket.owners[ticket.count++]={actor.handle.indirect,actor.actor,actor.animation,actor.data,actor.handle.generation};
                }
            request={photo_epoch,state_.serial,target,state_.scene,ticket.count,ticket.owners};
            pending_request_=request;before=before_queue_;capture=capture_client_;
        }
        const bool capture_ready=!before||before(capture,request);
        bool still_current=false;
        {Guard guard(*this);still_current=!cancelled_&&state_.serial==ticket.serial&&state_.photo_epoch==ticket.epoch;}
        const bool queued=capture_ready&&still_current&&refresh_->queue_cohort(ticket);
        bool cancel_queued=false;
        {
            Guard guard(*this);submitting_=false;
            cancel_queued=queued&&cancelled_;
            if(!queued)
            {
                state_.pending=false;
                if(!cancelled_)fail(capture_ready?Failure::busy:Failure::attachment);
                else state_.status=Status::cancelled;
            }
        }
        if(cancel_queued)cancel(photo_epoch,false);
        return queued&&!cancel_queued;
    }

    // True means native selected jobs are drained, not that audio has been
    // restored. A caller leaving Photo must subsequently call begin_playback
    // before discarding this scene or allowing native clocks to resume.
    bool cancel(std::uint64_t photo_epoch,bool close_session)
    {
        {Guard guard(*this);if(!ready_)return true;
            if(photo_epoch&&state_.photo_epoch&&photo_epoch!=state_.photo_epoch)return false;
            cancelled_=true;closing_=closing_||close_session;}
        const bool draining=refresh_->cancel(this);
        Guard guard(*this);
        if(!draining&&!submitting_)
        {state_.pending=false;if(!state_.waiting_attachments)state_.status=Status::cancelled;}
        return !draining&&!submitting_;
    }
    Snapshot snapshot()const
    {Guard guard(*this);auto copy=state_;copy.pending_audio_cleanup=audio_runtime_.has_pending_cleanup();return copy;}
    std::optional<SeekRequest> completed_seek()const
    {Guard guard(*this);return state_.waiting_attachments?std::optional<SeekRequest>(pending_request_):std::nullopt;}
    bool acknowledge_attachments(std::uint64_t epoch,std::uint64_t serial,bool success)
    {
        Guard guard(*this);
        if(!state_.waiting_attachments||epoch!=state_.photo_epoch||serial!=state_.serial)return false;
        if(!success)return fail(Failure::attachment);
        state_.waiting_attachments=false;state_.acknowledged_serial=serial;
        state_.status=cancelled_?Status::cancelled:Status::ready;state_.failure=Failure::none;return true;
    }
    // Called only AFTER a forced native Photo exit returned. Never veto native
    // level teardown. A transient read failure is not proof of destruction;
    // unrecovered live-scene plans remain retained for an explicit retry.
    bool abandon_after_forced_exit(std::uint64_t epoch)
    {
        {Guard guard(*this);if(!ready_)return true;}
        const bool drained=cancel(epoch,true);
        Guard guard(*this);
        std::uint8_t active=1;
        if(!native_cinematic_scene::detail::field(reader_,base_,0x3EC258C,active)||active)return false;
        native_exit_returned_=true;
        armed_=false;
        if(!drained||submitting_)return false;
        if((!state_.audio_restore_required&&!state_.recovery_required)||scene_retired())
        {clear_session();return true;}
        state_.status=Status::failed;state_.failure=Failure::audio_resume;return false;
    }

private:
    friend struct RuntimeTestAccess;
    // Native synchronous cancellation can re-enter this client on the same
    // thread. Only that exact instance is recursive; other threads still wait.
    struct Guard
    {
        const Runtime &runtime;const Runtime *previous=nullptr;bool acquired=false;
        explicit Guard(const Runtime &r):runtime(r),previous(locked_)
        {if(locked_!=&r){AcquireSRWLockExclusive(&r.gate_);locked_=&r;acquired=true;}}
        ~Guard(){if(acquired){locked_=previous;ReleaseSRWLockExclusive(&runtime.gate_);}}
    };
    static bool process_read(std::uintptr_t at,void *out,std::size_t size)
    {SIZE_T copied=0;return at>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),out,size,&copied)&&copied==size;}
    const native_cinematic_scene::Batch *read_scene()const
    {return native_cinematic_scene::read_batch_into(base_,size_,reader_,observed_,confirmed_,registry_)?&observed_:nullptr;}
    bool scene_retired()const
    {
        using native_cinematic_scene::detail::field;
        if(!state_.scene.indirect||!state_.scene.generation)return true;
        struct Life
        {std::uintptr_t object=0,state=0,current=0,descriptor=0;std::uint32_t generation=0,hash=0;
         bool operator==(const Life &)const=default;};
        const auto observe=[&](native_cinematic_scene::Handle handle,Life &out)
        {
            if(!handle.indirect||!handle.generation||!field(reader_,handle.indirect,8,out.object))return false;
            if(!out.object)return true;
            if(!field(reader_,out.object,0xBC,out.generation))return false;
            if(out.generation!=handle.generation)return true;
            if(!field(reader_,out.object,0xC0,out.state))return false;
            if(!out.state)return true;
            if(!field(reader_,out.state,0,out.current))return false;
            if(!out.current)return true;
            return field(reader_,out.current,0x10,out.descriptor)&&out.descriptor&&
                   field(reader_,out.descriptor,0x18,out.hash);
        };
        const auto retired=[&](native_cinematic_scene::Handle handle)
        {
            Life first{},second{};
            return observe(handle,first)&&observe(handle,second)&&first==second&&
                (!first.object||first.generation!=handle.generation||!first.state||!first.current||
                 first.hash!=cinematic_state::detail::playing_hash);
        };
        // Linked scenes have independent audio ownership. Retiring the main
        // process alone does not authorize discarding a still-live slave plan.
        if(!session_.links.count)return retired(state_.scene);
        for(std::size_t i=0;i<session_.links.count;++i)
            if(!retired(session_.scenes[i].process_handle))return false;
        return true;
    }
    bool fail(Failure why){state_.failure=why;state_.status=Status::failed;return false;}
    void retire_after_exit()
    {
        // Forced native teardown may retire the scene after the Photo exit
        // callback returns. Poll the retained generation identities only after
        // jobs have drained, so their late retirement cannot trap a new Photo
        // session behind an attachment acknowledgment that can no longer occur.
        if(native_exit_returned_&&!state_.pending&&!submitting_&&scene_retired())clear_session();
    }
    void clear_session()
    {
        // Best effort at the ownership boundary; maintenance() continues a
        // failed queue cleanup without retaining a dead scene's pointers.
        audio_runtime_.cleanup_pending();
        session_.clear();pending_scene_.clear();pending_request_={};
        for(auto &plan:audio_)plan={};audio_count_=0;
        armed_=false;cancelled_=false;closing_=false;committed_=false;native_exit_returned_=false;
        state_={};state_.status=ready_?Status::idle:Status::unavailable;
    }
    static bool validate_callback(void *self,const native_character_refresh::CohortTicket &ticket)
    {
        auto &r=*static_cast<Runtime*>(self);Guard guard(r);
        if(!r.state_.pending||r.state_.serial!=ticket.serial||r.state_.photo_epoch!=ticket.epoch||
           (!r.committed_&&r.cancelled_)||!r.frozen_(r.base_))return false;
        const auto current=r.read_scene();
        if(!current)return false;
        return r.committed_?native_cinematic_scene::same_lifetime(r.pending_scene_,*current):*current==r.pending_scene_;
    }
    static bool commit_callback(void *self,const native_character_refresh::CohortTicket &ticket)
    {
        auto &r=*static_cast<Runtime*>(self);Guard guard(r);
        if(r.cancelled_||r.state_.serial!=ticket.serial||r.state_.photo_epoch!=ticket.epoch)return false;
        r.state_.status=Status::decoding;
        const auto applied=r.receiver_.apply(r.pending_scene_,r.state_.target_time);
        r.state_.receiver_attempted=applied.attempted;r.state_.receiver_applied=applied.applied;
        // Even a partial native mutation requires audio/attachment recovery;
        // it cannot be labelled a harmless rejected UI request.
        if(applied||(!applied.rolled_back&&applied.attempted))r.state_.audio_restore_required=true;
        if(!applied&&!applied.rolled_back&&applied.attempted)r.state_.recovery_required=true;
        if(!applied)return r.fail(Failure::receiver);
        r.committed_=true;r.state_.current_time=r.state_.target_time;return true;
    }
    static void after_callback(void *self,const native_character_refresh::CohortTicket &ticket,
                               native_character_refresh::CohortCompletion completion)
    {
        auto &r=*static_cast<Runtime*>(self);Guard guard(r);
        if(r.state_.serial!=ticket.serial||r.state_.photo_epoch!=ticket.epoch)return;
        r.state_.pending=false;r.state_.completion=completion;
        const bool decoded=completion.committed&&completion.began==ticket.count&&
            completion.completed==std::array<std::uint32_t,3>{ticket.count,ticket.count,ticket.count};
        if(decoded)
        {
            r.state_.waiting_attachments=true;r.state_.status=Status::waiting_attachments;
            r.state_.current_time=r.state_.target_time;
        }
        else
        {
            if(completion.committed)r.state_.recovery_required=true;
            if(r.state_.failure==Failure::none)r.fail(Failure::refresh);
        }
    }
    inline static thread_local const Runtime *locked_=nullptr;
    mutable SRWLOCK gate_=SRWLOCK_INIT;
    std::uintptr_t base_=0;std::size_t size_=0;bool ready_=false,armed_=false,submitting_=false;
    bool cancelled_=false,closing_=false,committed_=false,native_exit_returned_=false;
    std::uint64_t next_serial_=0;Snapshot state_{};SeekRequest pending_request_{};
    native_cinematic_scene::Batch session_{},pending_scene_{};
    mutable native_cinematic_scene::Batch observed_{},confirmed_{};
    mutable native_cinematic_scene::RegistryWorkspace registry_{};
    std::array<native_cinematic_audio::Plan,native_cinematic_scene::max_linked_processes> audio_{};
    std::size_t audio_count_=0;
    Receiver receiver_{};native_cinematic_audio::Runtime audio_runtime_{};
    native_character_refresh::Runtime *refresh_=nullptr;
    bool (*reader_)(std::uintptr_t,void*,std::size_t)=&process_read;
    bool (*frozen_)(std::uintptr_t)=static_cast<bool(*)(std::uintptr_t)>(&native_photo::strictly_frozen);
    BeforeQueue before_queue_=nullptr;void *capture_client_=nullptr;
};
}
