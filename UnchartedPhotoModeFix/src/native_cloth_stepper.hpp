#pragma once

#include "native_photo_freeze.hpp"
#include "native_accessory_lock.hpp"
#include "performance_capture.hpp"
#include <MinHook.h>
#include <array>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <utility>

namespace cloth_pose
{
struct alignas(16) CollisionJoint { float position[4]{}; float rotation[4]{}; };
static_assert(sizeof(CollisionJoint)==32);

// Native callbacks own scheduling, allocations, skinning and solver execution.
// This adapter only supplies a bounded local time and current collision anchors
// during exact, validated Chloe callbacks. No world clock is ever written.
class NativeStepper
{
public:
    void set_accessories(accessory::Runtime *runtime){accessories_=runtime;}
    enum class Source : std::uint8_t { custom_pose, native_seek };
    struct Ticket
    {
        std::uintptr_t process=0,data=0,cloth=0,parent=0,parent_data=0;
        std::uint32_t generation=0,parent_generation=0;
        std::uint64_t epoch=0;
        int pose=-1;
        std::uint16_t child_count=0;
        Source source=Source::custom_pose;
        std::uint64_t serial=0;
    };
    struct Anchors
    {
        std::array<CollisionJoint,651> parent{};
        std::array<bool,651> parent_present{};
        std::array<CollisionJoint,109> child{};
        std::array<bool,109> child_present{};
    };
    struct Snapshot
    {
        bool installed=false;
        std::uint64_t local_steps=0,reset_steps=0,collider_reads=0,rejected=0;
        std::int32_t missing_joint=-1;
        std::uint64_t update_calls=0,post_calls=0,kick_calls=0,zero_time_queries=0;
    };

    bool install(std::uintptr_t base,std::size_t image_size)
    {
        if(attempted_ || (instance_ && instance_!=this)) return false;
        attempted_=true; base_=base;
        // Exact supported-build spans, before any hook transaction. Complete
        // function hashes/callsites are checked by the offline native fixtures.
        const std::array<std::pair<std::uintptr_t,const char *>,5> guards{{
            {0x1D3B720,"\x48\x8B\xC4\x57\x41\x54\x41\x55\x41\x56\x41\x57\x48\x81\xEC\xA0\x01\x00\x00"},
            {0x1897030,"\x40\x53\x48\x83\xEC\x30"},
            {0x1F3EED0,"\x41\x54\x48\x81\xEC\xA0\x00\x00\x00"},
            {0x1F3F6E0,"\x40\x53\x48\x83\xEC\x40\x48\xC7\x44\x24\x30\xFE\xFF\xFF\xFF"},
            {0x20B8290,"\x48\x89\x5C\x24\x18\x55\x57\x41\x56\x48\x8D\x6C\x24\xF0"}}};
        constexpr std::array<std::size_t,5> lengths{19,6,9,15,14};
        for(std::size_t i=0;i<guards.size();++i)
            if(!lengths[i] || guards[i].first+lengths[i]>image_size ||
               std::memcmp(reinterpret_cast<void *>(base+guards[i].first),guards[i].second,lengths[i])) return false;
        for(auto after:std::array<std::uintptr_t,4>{0x1D3B786,0x1F3EF39,0x1F3F286,0x1E5AC0D})
        {
            std::int32_t displacement=0;
            if(after>=image_size || *reinterpret_cast<std::uint8_t *>(base+after-5)!=0xE8) return false;
            std::memcpy(&displacement,reinterpret_cast<void *>(base+after-4),4);
            if(static_cast<std::intptr_t>(after)+displacement!=0x1897030) return false;
        }
        const auto status=MH_Initialize();
        if(status!=MH_OK && status!=MH_ERROR_ALREADY_INITIALIZED) return false;
        std::array<void *,5> targets{},detours{reinterpret_cast<void *>(&kick_hook),reinterpret_cast<void *>(&dt_hook),
            reinterpret_cast<void *>(&update_hook),reinterpret_cast<void *>(&post_hook),reinterpret_cast<void *>(&collider_hook)};
        std::array<void **,5> originals{reinterpret_cast<void **>(&kick_),reinterpret_cast<void **>(&dt_),
            reinterpret_cast<void **>(&update_),reinterpret_cast<void **>(&post_),reinterpret_cast<void **>(&collider_)};
        std::size_t created=0;
        for(std::size_t i=0;i<targets.size();++i)
        {
            targets[i]=reinterpret_cast<void *>(base+guards[i].first);
            if(MH_CreateHook(targets[i],detours[i],originals[i])!=MH_OK) break;
            ++created;
        }
        if(created!=targets.size())
        { for(std::size_t i=0;i<created;++i) MH_RemoveHook(targets[i]); return false; }
        instance_=this;
        bool queued=true;
        for(auto target:targets) queued=queued && MH_QueueEnableHook(target)==MH_OK;
        if(!queued || MH_ApplyQueued()!=MH_OK)
        {
            for(auto target:targets) MH_QueueDisableHook(target);
            MH_ApplyQueued();
            for(auto target:targets) MH_RemoveHook(target);
            instance_=nullptr; return false;
        }
        installed_=true;
        return true;
    }

    // Called after a complete posed child hierarchy, on its owning native
    // thread. Copying prevents retaining any parent/child scratch pointer.
    template<class Fill> bool publish(std::size_t rig,const Ticket &ticket,Fill &&fill)
    {
        const bool valid_source=ticket.source==Source::custom_pose ? ticket.pose>=0 :
            ticket.source==Source::native_seek && ticket.pose==-1 && ticket.epoch && ticket.serial;
        if(!installed_ || rig>=states_.size() || scope_ || !valid_source || !ticket.child_count || ticket.child_count>109) return false;
        AcquireSRWLockExclusive(&lock_);
        if(releasing_) { ReleaseSRWLockExclusive(&lock_);return false; }
        auto &state=states_[rig];
        const bool same_owner=state.ticket.process==ticket.process && state.ticket.generation==ticket.generation &&
            state.ticket.data==ticket.data && state.ticket.cloth==ticket.cloth;
        const bool changed=!same_owner || !same_source(state.ticket,ticket) || !state.active;
        if(!fill(state.anchors))
        {
            ++stats_.rejected;state.active=false;state.remaining=0;state.native_ready=false;
            state.reset=state.touched;update_pending();ReleaseSRWLockExclusive(&lock_);return false;
        }
        if(changed)
        { state.remaining=60;state.reset=true;state.touched=same_owner && state.touched;state.collision_failed=false;state.first_reset=false; }
        state.ticket=ticket;
        state.active=true;state.native_ready=false;
        processes_[rig].store(ticket.process,std::memory_order_release);
        data_[rig].store(ticket.data,std::memory_order_release);
        update_pending();
        ReleaseSRWLockExclusive(&lock_);
        return true;
    }

    // A native seek cannot be acknowledged merely because its anchors were
    // copied. The native solver must consume the reset and one local step for
    // this exact 64-bit transaction. Custom-pose counters cannot satisfy it.
    bool reset_acknowledged(std::size_t rig,const Ticket &ticket)
    {
        if(rig>=states_.size()) return false;
        AcquireSRWLockShared(&lock_);
        const auto &s=states_[rig];
        const bool ready=s.active && s.first_reset && !s.collision_failed &&
            s.ticket.process==ticket.process && s.ticket.generation==ticket.generation &&
            s.ticket.data==ticket.data && s.ticket.cloth==ticket.cloth && same_source(s.ticket,ticket);
        ReleaseSRWLockShared(&lock_);return ready;
    }

    void release()
    {
        AcquireSRWLockExclusive(&lock_);
        releasing_=true;
        for(auto &state:states_)
        {
            state.reset=state.touched;
            state.active=false;state.native_ready=false;state.remaining=0;
        }
        while(in_flight_[0] || in_flight_[1] || in_flight_[2])
            SleepConditionVariableSRW(&completed_,&lock_,INFINITE,0);
        update_pending();
        releasing_=false;
        ReleaseSRWLockExclusive(&lock_);
    }
    bool needs_release_observation() const { return pending_observation_.load(std::memory_order_acquire); }

    // The shared hierarchy middleware calls this AFTER an unmodified native
    // child evaluation when release is pending. It never writes engine state.
    void native_hierarchy_completed(std::uintptr_t data)
    {
        if(!installed_ || scope_) return;
        bool known=false;
        for(const auto &address:data_) known=known || address.load(std::memory_order_acquire)==data;
        if(!known) return;
        AcquireSRWLockExclusive(&lock_);
        for(auto &state:states_)
            if(state.ticket.data==data)
            {
                // A failed/thawed follower path also proves native output.
                // Stop using an earlier posed collider snapshot immediately.
                if(state.active)
                { state.active=false;state.remaining=0;state.reset=state.touched; }
                if(state.reset) state.native_ready=true;
            }
        update_pending();
        ReleaseSRWLockExclusive(&lock_);
    }
    Snapshot snapshot()
    {
        AcquireSRWLockShared(&lock_);
        auto out=stats_;out.installed=installed_;
        ReleaseSRWLockShared(&lock_);return out;
    }

    // Drag previews retain native reset obligations, but neither a queued
    // reset nor a settling callback may inject time or alter its history while
    // the user moves a target. The owner calls release() after enabling this
    // gate to wait for callbacks that had already started. Disable it after
    // mouse-up or the complete Photo release barrier.
    void defer_local_time(bool deferred)
    { local_time_deferred_.store(deferred,std::memory_order_release); }

private:
    friend struct StepperTestAccess;
    struct State
    {
        Ticket ticket{};Anchors anchors{};
        unsigned remaining=0;
        bool active=false,reset=false,native_ready=false,touched=false,collision_failed=false,first_reset=false;
    };
    struct Scope
    {
        NativeStepper *runtime;State *state;bool post,used_step=false,local_step=false;
        Snapshot stats{};
    };
    using ProcessCall=void (*)(void *);
    using ClockCall=float (*)();
    using ColliderCall=void *(*)(void *,void *,void *,void *,const CollisionJoint *,std::int32_t);
    static bool same_source(const Ticket &a,const Ticket &b)
    { return a.source==b.source && a.epoch==b.epoch && a.pose==b.pose && a.serial==b.serial; }

    void update_pending()
    {
        bool pending=false;
        for(std::size_t i=0;i<states_.size();++i)
        {
            const auto &state=states_[i];
            pending=pending || (!state.active && state.reset);
            if(!state.active && !state.reset)
            { processes_[i].store(0,std::memory_order_release);data_[i].store(0,std::memory_order_release); }
        }
        pending_observation_.store(pending,std::memory_order_release);
    }

    bool identity(const Ticket &ticket)
    {
        std::uint32_t generation=0,parent_generation=0;
        std::uintptr_t vtable=0,data=0,owner=0,indirect=0,parent=0,composite=0,cloth=0;
        std::uint32_t count=0;
        return native_photo::read(ticket.process,vtable) && vtable==base_+0x2BAF780 &&
            native_photo::read(ticket.process+0xBC,generation) && generation==ticket.generation &&
            native_photo::read(ticket.process+0x1A8,data) && data==ticket.data &&
            native_photo::read(ticket.process+0x238,composite) && native_photo::read(composite+8,owner) && owner==ticket.process &&
            native_photo::read(composite+0x140,count) && count==1 && native_photo::read(composite+0x148,cloth) && cloth==ticket.cloth &&
            native_photo::read(ticket.cloth+0x540,owner) && owner==ticket.process &&
            native_photo::read(ticket.process+0x4E0,indirect) && native_photo::read(indirect+8,parent) && parent==ticket.parent &&
            native_photo::read(ticket.process+0x4E8,parent_generation) && parent_generation==ticket.parent_generation &&
            native_photo::read(parent+0xBC,generation) && generation==parent_generation &&
            native_photo::read(parent+0x1A8,data) && data==ticket.parent_data;
    }
    void process(void *process,bool post)
    {
        performance_capture::Scope timing(performance_capture::Site::cloth_process);
        const auto address=reinterpret_cast<std::uintptr_t>(process);
        auto original=post ? post_ : update_;
        if(scope_)
        {
            auto *outer=scope_;scope_=nullptr;
            original(process);
            scope_=outer;return;
        }
        std::size_t index=states_.size();
        for(std::size_t i=0;i<states_.size();++i)
            if(processes_[i].load(std::memory_order_acquire)==address) { index=i;break; }
        if(index==states_.size()) { original(process);return; }
        AcquireSRWLockExclusive(&lock_);
        auto &state=states_[index];
        if(releasing_ || in_flight_[index])
        { ReleaseSRWLockExclusive(&lock_);original(process);return; }
        if(state.active && !native_photo::strictly_frozen(base_))
        {
            state.active=false;state.remaining=0;state.reset=state.touched;
            update_pending();
        }
        if((!state.remaining && !state.reset) || !identity(state.ticket) || (!state.active && (!state.reset || !state.native_ready)))
        { ReleaseSRWLockExclusive(&lock_);original(process);return; }
        if(!post) state.collision_failed=false;
        // Callback snapshots have pinned-module lifetime. Publication never
        // edits one while native code consumes it; no large stack copy and no
        // stepper lock are held across an engine call or animation reentry.
        callbacks_[index]=state;
        auto &running=callbacks_[index];
        in_flight_[index]=true;
        ReleaseSRWLockExclusive(&lock_);
        Scope scope{this,&running,post};scope_=&scope;
        if(post) ++scope.stats.post_calls;else ++scope.stats.update_calls;
        original(process);
        scope_=nullptr;
        AcquireSRWLockExclusive(&lock_);
        const bool same_owner=state.ticket.process==running.ticket.process && state.ticket.generation==running.ticket.generation &&
            state.ticket.cloth==running.ticket.cloth && state.ticket.data==running.ticket.data;
        if(same_owner)
        {
            if(state.active && running.active && same_source(state.ticket,running.ticket))
            {
                state.remaining=std::min(state.remaining,running.remaining);
                state.reset=running.reset;state.touched=state.touched || running.touched;
                state.collision_failed=running.collision_failed;
                state.first_reset=state.first_reset || running.first_reset;
            }
            else if(!state.active && !running.active)
            {
                state.reset=running.reset;state.touched=running.touched;
            }
            else if(running.touched)
            {
                // Release/new-pose publication may happen while native work
                // runs. Preserve its restoration obligation before waking the
                // release waiter; never revive its old selected pose.
                state.touched=true;state.reset=true;state.native_ready=false;
            }
        }
        stats_.local_steps+=scope.stats.local_steps;stats_.reset_steps+=scope.stats.reset_steps;
        stats_.collider_reads+=scope.stats.collider_reads;stats_.rejected+=scope.stats.rejected;
        stats_.update_calls+=scope.stats.update_calls;stats_.post_calls+=scope.stats.post_calls;
        stats_.kick_calls+=scope.stats.kick_calls;stats_.zero_time_queries+=scope.stats.zero_time_queries;
        if(scope.stats.missing_joint>=0) stats_.missing_joint=scope.stats.missing_joint;
        in_flight_[index]=false;update_pending();WakeAllConditionVariable(&completed_);
        ReleaseSRWLockExclusive(&lock_);
    }
    static void update_hook(void *process) { instance_->process(process,false); }
    static void post_hook(void *process) { instance_->process(process,true); }

    static float dt_hook()
    {
        auto &r=*instance_;
        const float native=r.dt_();
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-r.base_;
        // KickJob's timestep is the sole simulation gate used by a held rig.
        // The accessory scope belongs to that exact native callback only.
        if(accessory::Runtime::hold_local_time()&&caller==0x1D3B786)return 0.f;
        auto *scope=scope_;
        if(!scope || scope->runtime!=&r || native!=0.0f ||
           r.local_time_deferred_.load(std::memory_order_acquire)) return native;
        if(caller!=0x1D3B786 && caller!=0x1F3EF39 && caller!=0x1F3F286 && caller!=0x1E5AC0D) return native;
        ++scope->stats.zero_time_queries;
        auto &state=*scope->state;
        if(state.collision_failed || (!state.active && !state.native_ready) ||
           (!state.remaining && !state.reset) || !native_photo::strictly_frozen(r.base_)) return native;
        if(caller==0x1D3B786)
        {
            if(!scope->post || scope->used_step) return native;
            scope->used_step=true;scope->local_step=true;
        }
        return 1.0f/60.0f;
    }

    static void kick_hook(void *cloth)
    {
        performance_capture::Scope timing(performance_capture::Site::cloth_kick);
        auto &r=*instance_;auto *scope=scope_;
        if(r.accessories_&&r.accessories_->invoke_kick(cloth,r.kick_))return;
        if(!scope || scope->runtime!=&r || !scope->post ||
           r.local_time_deferred_.load(std::memory_order_acquire) ||
           scope->state->ticket.cloth!=reinterpret_cast<std::uintptr_t>(cloth))
        {
            auto *outer=scope_;scope_=nullptr;
            r.kick_(cloth);
            scope_=outer;return;
        }
        auto &state=*scope->state;
        ++scope->stats.kick_calls;
        std::uintptr_t current=0,previous=0;
        const bool reset=state.reset && !state.collision_failed &&
            native_photo::read(state.ticket.data+0x240,current) && current &&
            native_photo::read(state.ticket.data+0x248,previous);
        if(reset)
        {
            *reinterpret_cast<std::uint8_t *>(state.ticket.cloth+0x550)=1;
            std::memcpy(reinterpret_cast<void *>(state.ticket.data+0x248),&current,sizeof(current));
        }
        scope->local_step=false;
        r.kick_(cloth);
        if(reset) std::memcpy(reinterpret_cast<void *>(state.ticket.data+0x248),&previous,sizeof(previous));
        if(scope->local_step)
        {
            ++scope->stats.local_steps;state.touched=true;
            if(state.remaining) --state.remaining;
        }
        std::uint8_t pending=1;
        if(reset && native_photo::read(state.ticket.cloth+0x550,pending) && !pending)
        {
            state.reset=false;
            state.touched=state.active;
            if(scope->local_step) state.first_reset=true;
            ++scope->stats.reset_steps;
        }
    }

    static void *collider_hook(void *config,void *out,void *arg3,void *data,const CollisionJoint *source,std::int32_t joint)
    {
        auto &r=*instance_;auto *scope=scope_;
        if(!scope || scope->runtime!=&r || source || !scope->state->active)
            return r.collider_(config,out,arg3,data,source,joint);
        auto &state=*scope->state;
        const auto owner=reinterpret_cast<std::uintptr_t>(data);
        bool found=false;
        if(owner==state.ticket.parent_data)
        {
            found=joint>=0 && static_cast<std::size_t>(joint)<state.anchors.parent.size() && state.anchors.parent_present[joint];
            if(found) source=state.anchors.parent.data();
        }
        else if(owner==state.ticket.data)
        {
            found=joint>=0 && joint<state.ticket.child_count && state.anchors.child_present[joint];
            if(found) source=state.anchors.child.data();
        }
        else return r.collider_(config,out,arg3,data,source,joint);
        if(found) ++scope->stats.collider_reads;
        else { state.collision_failed=true;scope->stats.missing_joint=joint;++scope->stats.rejected; }
        return r.collider_(config,out,arg3,data,source,joint);
    }

    inline static NativeStepper *instance_=nullptr;
    inline static thread_local Scope *scope_=nullptr;
    SRWLOCK lock_=SRWLOCK_INIT;
    CONDITION_VARIABLE completed_=CONDITION_VARIABLE_INIT;
    std::array<State,mapping::rigs.size()> states_{};
    std::array<State,mapping::rigs.size()> callbacks_{};
    std::array<bool,mapping::rigs.size()> in_flight_{};
    bool releasing_=false;
    std::array<std::atomic<std::uintptr_t>,mapping::rigs.size()> processes_{};
    std::array<std::atomic<std::uintptr_t>,mapping::rigs.size()> data_{};
    std::atomic<bool> pending_observation_{false};
    std::atomic<bool> local_time_deferred_{false};
    Snapshot stats_{};
    ProcessCall kick_=nullptr,update_=nullptr,post_=nullptr;
    ClockCall dt_=nullptr;
    ColliderCall collider_=nullptr;
    accessory::Runtime *accessories_=nullptr;
    std::uintptr_t base_=0;
    bool installed_=false,attempted_=false;
};
}
