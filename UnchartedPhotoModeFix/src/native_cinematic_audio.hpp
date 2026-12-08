#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>
#include <utility>
#include "native_cinematic_plan.hpp"
#include "native_photo_freeze.hpp"
#include "native_process_context.hpp"
#include "native_photo_callback.hpp"

// The native wrappers deliberately discard sound-queue errors. One transparent
// queue observer records ONLY calls inside this component's owning-thread scope,
// so failure cannot discard the last handle to a newly allocated paused voice.
// This component never changes animation time or releases a simulation clock.
namespace native_cinematic_audio
{
enum class Failure { none, unavailable, unsupported_tracks, stale_scene, not_frozen,
                     wrong_thread, queue_rejected, creation_failed, subtitle_failed, tls };
struct Ownership
{
    std::uintptr_t handles=0, actor_handles=0, times=0;
    std::uint32_t authored=0, external_script=0, actor_script=0;
    std::int32_t selected=-1;
    std::uint8_t shared=0, shared_owner=0;
    bool operator==(const Ownership &) const = default;
};
struct Plan
{
    native_cinematic_scene::Snapshot scene{};
    Ownership audio{};
    bool has_track=false;
};

namespace detail
{
using native_cinematic_scene::detail::field;
template<class Reader>
bool ownership(Reader &read,const native_cinematic_scene::Snapshot &scene,Ownership &out)
{
    std::array<std::uint32_t,2> ids{};
    native_cinematic_scene::Handle external{};
    if(!scene.process||!scene.actor_count||scene.actor_count>native_cinematic_scene::max_actors||
       !field(read,scene.process,0x210,out.handles)||!out.handles||
       !field(read,scene.process,0x218,out.actor_handles)||
       !field(read,scene.process,0x230,out.times)||!out.times||
       !field(read,scene.process,0x238,out.selected)||
       !field(read,scene.process,0x23C,out.authored)||
       !field(read,scene.process,0x240,out.external_script)||
       !field(read,scene.process,0x244,out.actor_script)||
       !field(read,scene.process,0x28A,out.shared_owner)||
       !field(read,scene.process,0x28B,out.shared)||
       !native_cinematic_scene::detail::handle(read,scene.process,0x220,external)||
       !field(read,out.handles,0,ids)||ids[0]||external.indirect||external.generation||
       out.external_script||out.actor_script||out.shared||out.shared_owner||
       (out.selected!=1&&out.selected!=-1&&out.selected!=-2))return false;
    // The array may be allocated for every actor even though legacy per-actor
    // sound is unused. Reject actual handles, not an otherwise harmless array.
    if(out.actor_handles)
        for(std::size_t i=0;i<scene.actor_count;++i)
        {
            native_cinematic_scene::Handle actor{};
            if(!native_cinematic_scene::detail::handle(read,out.actor_handles,i*16,actor)||
               actor.indirect||actor.generation)return false;
        }
    std::array<float,2> times{};
    if(!field(read,out.times,0,times)||!std::isfinite(times[1]))return false;
    if(out.authored)return out.selected==1;
    return !ids[1]&&out.selected!=1;
}
}

class Runtime
{
public:
    Runtime()=default;
    Runtime(const Runtime &)=delete;
    Runtime &operator=(const Runtime &)=delete;
    bool install(std::uintptr_t base,std::size_t size)
    {
        if(attempted_)return installed()&&base==base_&&size==size_;
        attempted_=true;
        if(instance_||!base||size<0x7047000||base>std::numeric_limits<std::uintptr_t>::max()-size)
            return fail(Failure::unavailable);
        for(const auto &s:signatures)
        {
            std::array<std::uint8_t,23> bytes{};
            if(!executable(base+s.rva,bytes.size())||!read(base+s.rva,bytes)||bytes!=s.bytes)
                return fail(Failure::unavailable);
        }
        const auto init=MH_Initialize();
        if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)return fail(Failure::unavailable);
        auto *target=reinterpret_cast<void *>(base+queue_rva);
        if(MH_CreateHook(target,reinterpret_cast<void *>(&queue_hook),reinterpret_cast<void **>(&queue_))!=MH_OK)
            return fail(Failure::unavailable);
        HMODULE module=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&queue_hook),&module))
        {MH_RemoveHook(target);queue_=nullptr;return fail(Failure::unavailable);}
        base_=base;size_=size;instance_=this;
        start_=reinterpret_cast<Start>(base+0x1E91510);
        stop_=reinterpret_cast<Unary>(base+0x1E91E50);
        subtitles_=reinterpret_cast<Unary>(base+0x1E91B70);
        pause_=reinterpret_cast<Pause>(base+0x1E920A0);
        get_context_=reinterpret_cast<GetContext>(base+0x16A2E80);
        set_context_=reinterpret_cast<SetContext>(base+0x16A2ED0);
        if(MH_EnableHook(target)!=MH_OK)
        {
            // A partial activation may already have entered the original;
            // retain its pinned owner/trampoline and leave a pass-through hook.
            MH_DisableHook(target);return fail(Failure::unavailable);
        }
        ready_.store(true,std::memory_order_release);failure_=Failure::none;return true;
    }
    bool installed() const{return ready_.load(std::memory_order_acquire);}
    Failure failure() const{return failure_.load(std::memory_order_relaxed);}
    bool has_pending_cleanup() const{return pending_cleanup_.load(std::memory_order_acquire)!=0;}
    // A scene can retire without another playback request. Drain only retained
    // sound IDs in an authorized native callback; no scene pointer, animation,
    // clock, subtitle instance or replacement voice is touched here.
    bool cleanup_pending()
    {
        if(!has_pending_cleanup())return true;
        if(!installed()||!native_photo_callback::authorized())return false;
        native_photo_callback::Action native_action;
        if(!native_action)return false;
        owner_thread_=GetCurrentThreadId();
        bool complete=true;
        for(auto &id:orphans_)if(id)
        {if(stop_id(id)){id=0;pending_cleanup_.fetch_sub(1,std::memory_order_release);}else complete=false;}
        return complete;
    }

    // Read-only capture. Plans retain authored/process ownership, not a forever
    // fixed sound ID: repeated frozen seeks and failed resume retries replace it.
    bool capture(const native_cinematic_scene::Snapshot &scene,Plan &out)
    {
        if(!installed())return fail(Failure::unavailable);
        auto reader=reader_;
        Ownership first{},second{};
        if(!detail::ownership(reader,scene,first)||!detail::ownership(reader,scene,second)||first!=second)
            return fail(Failure::unsupported_tracks);
        Plan candidate{scene,first,first.authored!=0};
        if(!same_context(candidate))return fail(Failure::stale_scene);
        out=candidate;failure_=Failure::none;return true;
    }
    bool same_context(const Plan &plan) const
    {
        if(!installed())return false;
        const auto current=native_cinematic_scene::read_process(base_,size_,plan.scene.process_handle,reader_);
        if(!current||!native_cinematic_scene::same_lifetime(plan.scene,*current.snapshot))return false;
        Ownership audio{};
        auto reader=reader_;
        return detail::ownership(reader,*current.snapshot,audio)&&audio==plan.audio&&
            plan.has_track==(audio.authored!=0);
    }

    // Authorized native Photo callback only, before clock release, with no body,
    // facial, cohort or cloth gate held. All new voices are prepared paused.
    // Queue acceptance is checked before success; already audible samples from
    // a later activation failure cannot be rolled back. Failure always vetoes
    // playback and attempts checked cleanup, retaining any failed-cleanup ID.
    bool restore_before_resume(std::span<const Plan> plans,float seconds)
    {
        if(!installed()||plans.empty()||plans.size()>8||!std::isfinite(seconds)||seconds<0)
            return fail(Failure::unavailable);
        const auto thread=GetCurrentThreadId();
        if(!native_photo_callback::authorized())return fail(Failure::wrong_thread);
        // This bounded batch has no scheduler/body/capture waits. Keep native
        // resources alive through both each wrapper and its returned-handle
        // validation; an exit cannot retire them in the gap between those steps.
        native_photo_callback::Action native_action;
        if(!native_action)return fail(Failure::wrong_thread);
        owner_thread_=thread;
        if(tls_scope_)return fail(Failure::wrong_thread);
        if(!frozen())return fail(Failure::not_frozen);
        std::uint8_t sound_ready=0;
        if(!read(base_+sound_manager_rva+0x80,sound_ready)||sound_ready!=1)
            return fail(Failure::unavailable);
        for(std::size_t i=0;i<plans.size();++i)
        {
            if(!same_context(plans[i])||seconds>=plans[i].scene.duration)return fail(Failure::stale_scene);
            for(std::size_t j=0;j<i;++j)
                if(plans[i].scene.process==plans[j].scene.process)return fail(Failure::stale_scene);
        }
        if(!cleanup_orphans(plans))return fail(Failure::queue_rejected);
        // Native Stop also closes the old subtitle instance. Its queue observer
        // makes the otherwise unchecked sound-handle clearing recoverable.
        for(const auto &plan:plans)
            if(plan.has_track&&!stop_checked(plan))return fail(Failure::queue_rejected);
        std::array<std::uint32_t,8> created{};
        const auto rollback=[&](Failure reason)
        {
            for(std::size_t i=0;i<plans.size();++i)
                if(created[i])cleanup_created(plans[i],created[i]);
            return fail(reason);
        };
        for(std::size_t i=0;i<plans.size();++i)
        {
            const auto &plan=plans[i];
            if(!frozen()||!same_context(plan))return rollback(Failure::stale_scene);
            if(!plan.has_track)continue;
            Scope scope{};
            bool started=false;
            const bool context_ok=in_context(plan,[&]
            {
                Observe observing(scope);
                started=start_(
                    reinterpret_cast<void *>(plan.scene.process),1,plan.audio.authored,seconds,true);
            });
            std::uint32_t id=0;
            if(!read(plan.audio.handles+4,id))
            {
                if(scope.count==1&&scope.calls[0].command==10)created[i]=scope.calls[0].id;
                return rollback(Failure::stale_scene);
            }
            // Positive StartOne may replace a newly allocated ID with zero when
            // its command10 queue insertion fails. The transparent observer kept
            // that exact ID; never infer it from an allocator counter or pointer.
            if(!id&&scope.count==1&&scope.calls[0].command==10)id=scope.calls[0].id;
            created[i]=id;
            if(!context_ok)return rollback(Failure::tls);
            if(!started||!id||!scope.ok())return rollback(Failure::creation_failed);
            if(!in_context(plan,[&]{subtitles_(reinterpret_cast<void *>(plan.scene.process));}))
                return rollback(Failure::tls);
            std::array<std::uint32_t,2> subtitle{};
            if(!read(plan.scene.process+0x378,subtitle)||subtitle[0]!=id||subtitle[1]!=plan.scene.cinematic_id)
                return rollback(Failure::subtitle_failed);
        }
        for(std::size_t i=0;i<plans.size();++i)
        {
            if(!frozen()||!same_context(plans[i]))return rollback(Failure::stale_scene);
            if(!created[i])continue;
            Scope scope{};
            if(!in_context(plans[i],[&]{Observe observing(scope);pause_(
                reinterpret_cast<void *>(plans[i].scene.process),false);}))return rollback(Failure::tls);
            if(!scope.ok()||scope.count!=1||scope.calls[0].id!=created[i]||scope.calls[0].command!=3)
                return rollback(Failure::queue_rejected);
        }
        failure_=Failure::none;return true;
    }

private:
    friend struct AudioTestAccess;
    struct Signature{std::uintptr_t rva;std::array<std::uint8_t,23> bytes;};
    inline static constexpr std::uintptr_t queue_rva=0x1B693C0,sound_manager_rva=0x6919C40;
    inline static constexpr std::array<Signature,8> signatures{{
        {0x1E91510,{0x40,0x55,0x53,0x56,0x57,0x41,0x56,0x48,0x8D,0xAC,0x24,0x30,0xFC,0xFF,0xFF,0x48,0x81,0xEC,0xD0,0x04,0,0,0xC5}},
        {0x1E91B70,{0x40,0x53,0x48,0x83,0xEC,0x40,0x8B,0x81,0x38,0x02,0,0,0x48,0x8B,0xD9,0x83,0xF8,0xFF,0x0F,0x84,0x65,0x01,0}},
        {0x1E91E50,{0x40,0x53,0x41,0x56,0x48,0x83,0xEC,0x68,0x8B,0x91,0x60,0x01,0,0,0x45,0x33,0xF6,0x8B,0x81,0x7C,0x03,0,0}},
        {0x1E920A0,{0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7C,0x24,0x20,0x41,0x56,0x48}},
        {queue_rva,{0x40,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x83,0xEC,0x30,0x48,0xC7,0x44,0x24,0x20,0xFE,0xFF,0xFF,0xFF}},
        {0x16A2E80,{0x48,0x83,0xEC,0x28,0x8B,0x0D,0x4A,0x81,0x95,0x01,0xFF,0x15,0xA0,0x37,0xF3,0,0x48,0x83,0xB8,0x90,0,0,0}},
        {0x16A2ED0,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x81,0xEC,0x30,0x04,0,0,0x48,0x8B,0x05,0x94,0x1C,0x95,0x01,0x48,0x33,0xC4}},
        {0x1B49FA0,{0x44,0x8B,0xC9,0x48,0xC7,0x05,0x92,0xFC,0xDC,0x04,0,0,0,0,0x85,0xC9,0x74,0x59,0x48,0x8B,0x05,0x3F,0x11}}
    }};
    using Queue=std::uint32_t (*)(void *,std::uint32_t,const void *);
    using Start=bool (*)(void *,int,std::uint32_t,float,bool);
    using Unary=void (*)(void *);
    using Pause=void (*)(void *,bool);
    using GetContext=void *(*)();
    using SetContext=void (*)(void *);
    struct Call{std::uint32_t id=0,result=0;std::uint8_t command=0;};
    struct Scope
    {
        std::array<Call,4> calls{};std::size_t count=0;bool overflow=false;
        bool ok() const
        {if(overflow)return false;for(std::size_t i=0;i<count;++i)if(!calls[i].id||calls[i].result!=calls[i].id)return false;return true;}
    };
    struct Observe
    {
        explicit Observe(Scope &scope){tls_scope_=&scope;}
        ~Observe(){tls_scope_=nullptr;}
    };
    static std::uint32_t queue_hook(void *manager,std::uint32_t id,const void *descriptor)
    {
        auto &runtime=*instance_;
        auto *scope=tls_scope_;
        std::size_t index=0;
        const bool observe=scope&&runtime.installed()&&
            reinterpret_cast<std::uintptr_t>(manager)==runtime.base_+sound_manager_rva;
        if(observe)
        {
            index=scope->count++;
            if(index<scope->calls.size())scope->calls[index]={id,0,static_cast<const std::uint8_t *>(descriptor)[3]};
            else scope->overflow=true;
        }
        const auto result=runtime.queue_(manager,id,descriptor);
        if(observe&&index<scope->calls.size())scope->calls[index].result=result;
        return result;
    }
    static bool memory_reader(std::uintptr_t at,void *out,std::size_t size)
    {SIZE_T copied=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(at),out,size,&copied)&&copied==size;}
    template<class T>bool read(std::uintptr_t at,T &out) const{return reader_(at,&out,sizeof(out));}
    static bool memory_writer(std::uintptr_t at,const void *value,std::size_t size)
    {SIZE_T copied=0;return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(at),value,size,&copied)&&copied==size;}
    template<class T>bool write(std::uintptr_t at,const T &value)
    {native_photo_callback::Action action;return action&&writer_(at,&value,sizeof(value));}
    static bool executable(std::uintptr_t at,std::size_t count)
    {
        MEMORY_BASIC_INFORMATION m{};
        if(!VirtualQuery(reinterpret_cast<const void *>(at),&m,sizeof(m))||m.State!=MEM_COMMIT||(m.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        const auto access=m.Protect&0xFF;
        const auto offset=at-reinterpret_cast<std::uintptr_t>(m.BaseAddress);
        return (access==PAGE_EXECUTE_READ||access==PAGE_EXECUTE_READWRITE||access==PAGE_EXECUTE_WRITECOPY)&&offset<=m.RegionSize&&count<=m.RegionSize-offset;
    }
    bool frozen() const{return frozen_(base_);}
    bool fail(Failure failure){failure_=failure;return false;}
    template<class Function>bool in_context(const Plan &plan,Function &&function)
    {
        native_photo_callback::Action action;
        if(!action||!same_context(plan))return false;
        return static_cast<bool>(native_process_context::invoke(base_,
            {reader_,writer_,tls_value_,get_context_,set_context_},
            reinterpret_cast<void *>(plan.scene.process),std::forward<Function>(function)));
    }
    bool stop_checked(const Plan &plan)
    {
        std::uint32_t old_id=0;
        if(!same_context(plan)||!read(plan.audio.handles+4,old_id))return false;
        Scope scope{};
        if(!in_context(plan,[&]{Observe observing(scope);stop_(reinterpret_cast<void *>(plan.scene.process));}))
        {if(old_id&&!scope.ok())retain(old_id);return false;}
        if(scope.ok()&&(!old_id||(scope.count==1&&scope.calls[0].id==old_id&&scope.calls[0].command==0)))return true;
        // A naturally completed/recycled ID needs no stop. This check mirrors
        // only the native lookup's bounded generation comparison, without its
        // global last-voice cache write or an unlocked engine call.
        if(old_id&&voice_expired(old_id))return true;
        std::uint32_t current=0;
        if(old_id&&same_context(plan)&&read(plan.audio.handles+4,current)&&!current)
            write(plan.audio.handles+4,old_id); // Restore only the native wrapper's unacknowledged clear.
        return false;
    }
    bool stop_id(std::uint32_t id)
    {
        native_photo_callback::Action action;
        if(!action)return false;
        // Use the real queue entry, which generation-checks the sound ID while
        // holding its own native lock. We never read/mutate a voice allocator.
        std::array<std::uint8_t,48> command{};command[2]=3;
        return queue_(reinterpret_cast<void *>(base_+sound_manager_rva),id,command.data())==id||voice_expired(id);
    }
    bool voice_expired(std::uint32_t id) const
    {
        const std::uint32_t index=id&0xFFFF;
        if(!id||index>384)return true;
        std::uintptr_t pool=0,confirmed=0;
        std::uint32_t first=0,second=0;
        if(!read(base_+0x691B0F8,pool)||!pool||pool>std::numeric_limits<std::uintptr_t>::max()-0xA2004||
           !read(pool+index*0x6C0,first)||!read(pool+index*0x6C0,second)||
           !read(base_+0x691B0F8,confirmed)||pool!=confirmed||first!=second)return false;
        return first!=id;
    }
    void cleanup_created(const Plan &plan,std::uint32_t id)
    {
        std::uint32_t current=0;
        const bool context=same_context(plan)&&read(plan.audio.handles+4,current);
        // Reuse native subtitle/stop teardown while this scene is alive. Restore
        // only a zero slot lost by StartOne's failed command10, never another ID.
        if(context&&(current==id||(!current&&write(plan.audio.handles+4,id))))
        {
            if(stop_checked(plan))return;
        }
        else if(stop_id(id))return;
        // Keep a bounded process-lifetime recovery record even if a scene dies
        // before its native handle slot can be restored. No pointer is retained.
        retain(id);
    }
    void retain(std::uint32_t id)
    {
        for(auto pending:orphans_)if(pending==id)return;
        for(auto &pending:orphans_)if(!pending){pending=id;pending_cleanup_.fetch_add(1,std::memory_order_release);return;}
        // At most eight voices can be created, and pending cleanup is required
        // before another batch starts, so this capacity cannot be exceeded.
    }
    bool cleanup_orphans(std::span<const Plan> plans)
    {
        bool complete=true;
        for(auto &id:orphans_)if(id)
        {
            bool handled=false;
            for(const auto &plan:plans)
            {
                std::uint32_t current=0;
                if(same_context(plan)&&read(plan.audio.handles+4,current)&&current==id)
                {handled=true;if(stop_checked(plan)){id=0;pending_cleanup_.fetch_sub(1,std::memory_order_release);}else complete=false;break;}
            }
            if(!handled){if(stop_id(id)){id=0;pending_cleanup_.fetch_sub(1,std::memory_order_release);}else complete=false;}
        }
        return complete;
    }
    inline static Runtime *instance_=nullptr;
    inline static thread_local Scope *tls_scope_=nullptr;
    Queue queue_=nullptr;
    Start start_=nullptr;Unary stop_=nullptr,subtitles_=nullptr;Pause pause_=nullptr;
    GetContext get_context_=nullptr;SetContext set_context_=nullptr;
    LPVOID (WINAPI *tls_value_)(DWORD)=&TlsGetValue;
    bool (*reader_)(std::uintptr_t,void *,std::size_t)=&memory_reader;
    bool (*writer_)(std::uintptr_t,const void *,std::size_t)=&memory_writer;
    bool (*frozen_)(std::uintptr_t)=static_cast<bool (*)(std::uintptr_t)>(&native_photo::strictly_frozen);
    std::uintptr_t base_=0;std::size_t size_=0;
    std::atomic<bool> ready_{false};bool attempted_=false;
    // Diagnostic last accepted native callback worker; never an ownership token.
    DWORD owner_thread_=0;
    std::atomic<Failure> failure_{Failure::unavailable};
    std::array<std::uint32_t,8> orphans_{};
    std::atomic<std::uint32_t> pending_cleanup_{0};
};
}
