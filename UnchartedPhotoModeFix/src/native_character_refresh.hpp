#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>
#include <intrin.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include "native_photo_freeze.hpp"
#include "native_character_refresh_layout.hpp"

namespace native_character_refresh
{
struct Identity
{
    std::uintptr_t indirect=0,actor=0,animation=0,data=0;
    std::uint32_t generation=0;
    bool operator==(const Identity &) const = default;
};
struct Completion
{
    std::uint32_t phase=0,phases=0;
    bool began=false,cancelled=false;
};
struct Ticket
{
    Identity owner{};
    std::uint64_t epoch=0,serial=0;
    void *client=nullptr;
    // These callbacks run inside the native phase's exclusive service gate.
    // Lock order is service -> client. They must not acquire a body/facial gate,
    // throw, retain native job storage, or re-enter queue/pending. Synchronous
    // lifecycle cancellation is supported, including from native callbacks.
    bool (*validate)(void *,const Ticket &)=nullptr;
    // Engine creator phase, after construction and before dispatch. Queries and
    // copied value preparation only. False leaves the original pause byte set.
    bool (*prepare)(void *,const Ticket &)=nullptr;
    void (*begin)(void *,const Ticket &)=nullptr;
    void (*after)(void *,const Ticket &,Completion)=nullptr;
};

inline constexpr std::size_t maximum_cohort=64;
enum class CohortFailure : std::uint8_t
{
    none, cancelled, not_frozen, invalid_owner, incomplete_membership,
    duplicate_job, invalid_job, validation_rejected, commit_rejected,
    missing_publication, phase_order, incomplete_phases, reentrant_job
};
struct CohortCompletion
{
    std::uint32_t category=0,members=0,collected=0,began=0,examined_passes=0;
    // Number of members that returned from each native phase (indices 0..2).
    std::array<std::uint32_t,3> completed{};
    bool commit_started=false,committed=false,cancelled=false;
    CohortFailure failure=CohortFailure::none;
    // Copied first rejected nested entry, for diagnosis without retaining a job.
    std::uint8_t rejected_phase=0,outer_phase=0,entered_phases=0,returned_phases=0;
};
struct CohortTicket
{
    std::array<Identity,maximum_cohort> owners{};
    std::uint32_t count=0;
    std::uint64_t epoch=0,serial=0;
    void *client=nullptr;
    // Same lock/reentrancy restrictions as Ticket. validate is read-only.
    bool (*validate)(void *,const CohortTicket &)=nullptr;
    // Explicit engine-owner boundary: after every requested fresh job has been
    // collected and before the first native worker publication. Only a client
    // with independently proved native calling/lifetime semantics may mutate
    // its scene here. Returning false cannot undo work it already performed.
    // It must not submit or wait for animation jobs while this gate is held.
    bool (*commit)(void *,const CohortTicket &)=nullptr;
    // Exactly once at scheduler return, after native waits; no job pointer is
    // exposed or retained. A cancelled queued request that never entered a
    // scheduler has no completion callback, matching single-ticket cancellation.
    void (*after)(void *,const CohortTicket &,CohortCompletion)=nullptr;
};

// Copied provenance for observers invoked synchronously by a selected native
// phase. This is not a solved-output snapshot or permission to retain a job.
struct CohortObservation
{
    Identity owner{};
    void *client=nullptr;
    std::uint64_t epoch=0,serial=0;
    std::uint32_t phase=0;
    bool operator==(const CohortObservation &) const = default;
};

class Runtime
{
public:
    Runtime()=default;
    Runtime(const Runtime &)=delete;
    Runtime &operator=(const Runtime &)=delete;
    bool install(std::uintptr_t base,std::size_t size)
    {
        if(attempted_)return installed()&&base==base_;
        attempted_=true;
        if(instance_||!base||base>std::numeric_limits<std::uintptr_t>::max()-size||size<0x3FE1090)
            return fail("Frozen character refresh image identity is invalid.");
        for(const auto &s:layout::signatures)
        {
            std::array<std::uint8_t,24> actual{};
            if(s.rva>size||s.bytes.size()>size-s.rva||!executable(base+s.rva,s.bytes.size())||
                !read(base+s.rva,actual)||actual!=s.bytes)
                return fail("Frozen character refresh signature differs; no hook changed.");
        }
        std::array<std::uint8_t,10> publication{};
        if(!executable(base+layout::first_publication_return-10,publication.size())||
            !read(base+layout::first_publication_return-10,publication)||publication!=layout::publication_call)
            return fail("Frozen character refresh publication call differs; no hook changed.");
        const auto initialized=MH_Initialize();
        if(initialized!=MH_OK&&initialized!=MH_ERROR_ALREADY_INITIALIZED)
            return fail("Frozen character refresh hook library initialization failed.");
        base_=base;
        const std::array<void *,7> detours{reinterpret_cast<void *>(&create_hook),reinterpret_cast<void *>(&first_hook),
            reinterpret_cast<void *>(&second_hook),reinterpret_cast<void *>(&third_hook),reinterpret_cast<void *>(&begin_hook),
            reinterpret_cast<void *>(&scheduler_hook),reinterpret_cast<void *>(&publisher_hook)};
        std::size_t prepared=0;
        for(;prepared<detours.size();++prepared)
            if(MH_CreateHook(target(prepared),detours[prepared],&originals_[prepared])!=MH_OK)
            {
                for(std::size_t i=0;i<prepared;++i)MH_RemoveHook(target(i));
                originals_={};return fail("Frozen character refresh preparation failed; none enabled.");
            }
        HMODULE module=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&create_hook),&module))
        {
            for(std::size_t i=0;i<originals_.size();++i)MH_RemoveHook(target(i));
            originals_={};return fail("Frozen character refresh host could not be pinned.");
        }
        instance_=this;
        for(std::size_t i=0;i<originals_.size();++i)
            if(MH_QueueEnableHook(target(i))!=MH_OK)return rollback("Frozen character refresh activation queue failed.");
        if(MH_ApplyQueued()!=MH_OK)return rollback("Frozen character refresh activation failed.");
        error_=nullptr;ready_.store(true,std::memory_order_release);return true;
    }
    bool installed() const{return ready_.load(std::memory_order_acquire);}
    const char *error() const{return error_;}

    static std::optional<CohortObservation> current_cohort()
    {
        if(!tls_observation_ || !tls_cohort_member_ || !tls_cohort_member_->began)return std::nullopt;
        return tls_observation_;
    }

    // One bounded request across all clients. The caller must release its own
    // locks before queueing. No callback/native animation call occurs here.
    bool queue(const Ticket &ticket)
    {
        if(!installed()||!ticket.client||!ticket.validate||!ticket.prepare||!ticket.begin||!ticket.after||!ticket.epoch||!ticket.serial)
            return false;
        Guard guard(gate_);
        if(queued_||active_job_.load()||cohort_live_.load()||!valid_owner(ticket.owner)||!native_photo::strictly_frozen(base_))return false;
        ticket_=ticket;cancelled_=false;began_=false;phases_=0;queued_=true;
        target_data_.store(ticket.owner.data,std::memory_order_release);return true;
    }
    bool queue_cohort(const CohortTicket &ticket)
    {
        if(!installed()||!ticket.client||!ticket.validate||!ticket.commit||!ticket.after||
            !ticket.epoch||!ticket.serial||!ticket.count||ticket.count>maximum_cohort)return false;
        Guard guard(gate_);
        if(queued_||active_job_.load()||cohort_live_.load()||!native_photo::strictly_frozen(base_))return false;
        for(std::size_t i=0;i<ticket.count;++i)
        {
            if(!valid_owner(ticket.owners[i]))return false;
            for(std::size_t j=0;j<i;++j)
                if(ticket.owners[i].data==ticket.owners[j].data||ticket.owners[i].actor==ticket.owners[j].actor)return false;
        }
        cohort_ticket_=ticket;cohort_members_={};cohort_result_={};cohort_result_.members=ticket.count;
        cohort_queued_=true;cohort_collecting_=false;cohort_publication_=false;
        cohort_live_.store(true,std::memory_order_release);return true;
    }
    // Waits only for a currently executing phase. Returns true while a selected
    // job is still draining through the native dependency chain. After begin,
    // cancellation cannot undo client engine work; it only prohibits new work.
    bool cancel(void *client)
    {
        if(tls_runtime_==this)
        {
            if(cohort_live_.load()&&cohort_ticket_.client==client)return cancel_cohort();
            if(ticket_.client!=client)return false;
            cancelled_=true;queued_=false;target_data_.store(0,std::memory_order_release);
            return active_job_.load()!=0;
        }
        Guard guard(gate_);
        if(cohort_live_.load()&&cohort_ticket_.client==client)return cancel_cohort();
        if(ticket_.client!=client)return false;
        cancelled_=true;queued_=false;target_data_.store(0,std::memory_order_release);
        return active_job_.load()!=0;
    }
    bool pending(void *client) const
    {
        Guard guard(gate_);return (ticket_.client==client&&(queued_||active_job_.load()!=0))||
            (cohort_live_.load()&&cohort_ticket_.client==client);
    }

private:
    friend struct RuntimeTestAccess;
    struct CohortMember
    {
        std::uintptr_t job=0;
        std::uint32_t phases=0,entered=0;
        std::uint8_t original_pause=1;
        bool began=false;
    };
    struct SchedulerPass {Runtime *runtime=nullptr;bool paused=false;};
    struct Guard
    {
        SRWLOCK &lock;explicit Guard(SRWLOCK &value):lock(value){AcquireSRWLockExclusive(&lock);}
        ~Guard(){ReleaseSRWLockExclusive(&lock);}
    };
    struct PhaseScope
    {
        Runtime *previous=tls_runtime_;std::uint32_t phase=tls_phase_;
        std::optional<CohortObservation> observation=tls_observation_;
        PhaseScope(Runtime &runtime,std::uint32_t current)
        {tls_runtime_=&runtime;tls_phase_=current;tls_observation_.reset();}
        ~PhaseScope(){tls_runtime_=previous;tls_phase_=phase;tls_observation_=observation;}
    };
    using Create=void (*)(void *,void *);using Job=void (*)(void *);using Begin=void (*)(void *,float);
    using Scheduler=void (*)(void *,std::uint32_t,bool,void *);
    using Publisher=bool (*)(void *,bool);
    template<class T>static bool read(std::uintptr_t at,T &out){return native_photo::read(at,out);}
    static bool executable(std::uintptr_t address,std::size_t size)
    {
        MEMORY_BASIC_INFORMATION m{};
        if(VirtualQuery(reinterpret_cast<void *>(address),&m,sizeof(m))!=sizeof(m)||m.State!=MEM_COMMIT||
            (m.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        const auto a=m.Protect&0xff;const auto start=reinterpret_cast<std::uintptr_t>(m.BaseAddress);
        return (a==PAGE_EXECUTE_READ||a==PAGE_EXECUTE_READWRITE||a==PAGE_EXECUTE_WRITECOPY)&&
            address>=start&&address-start<=m.RegionSize&&size<=m.RegionSize-(address-start);
    }
    static bool writable(std::uintptr_t address,std::size_t size)
    {
        MEMORY_BASIC_INFORMATION m{};
        if(VirtualQuery(reinterpret_cast<void *>(address),&m,sizeof(m))!=sizeof(m)||m.State!=MEM_COMMIT||
            (m.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        const auto a=m.Protect&0xff;const auto start=reinterpret_cast<std::uintptr_t>(m.BaseAddress);
        return (a==PAGE_READWRITE||a==PAGE_WRITECOPY)&&address>=start&&address-start<=m.RegionSize&&
            size<=m.RegionSize-(address-start);
    }
    bool valid_owner(const Identity &o) const
    {
        std::uintptr_t value=0;std::uint32_t generation=0;
        return o.actor&&o.generation&&read(o.indirect+8,value)&&value==o.actor&&
            read(o.actor+0xBC,generation)&&generation==o.generation&&
            read(o.actor+0x1A0,value)&&value==o.animation&&read(o.animation+0x20,value)&&value==o.data&&
            read(o.data+0x10,value)&&value==o.animation&&read(o.data+0x1A8,value)&&value==o.indirect&&
            read(o.data+0x1B0,generation)&&generation==o.generation;
    }
    bool zero_job(std::uintptr_t job,const Identity &o) const
    {
        std::uintptr_t value=0;float dt=1,accumulated=1,scale=0;std::uint8_t paused=0;
        return read(job,value)&&value==o.animation&&read(job+8,value)&&value==o.data&&
            read(job+0x10,dt)&&std::isfinite(dt)&&dt==0&&read(job+0x14,paused)&&paused<=1&&
            read(o.data+0x2D4,accumulated)&&std::isfinite(accumulated)&&accumulated==0&&
            read(o.data+0xC,scale)&&std::isfinite(scale)&&scale>0&&(accumulated+dt)*scale==0;
    }
    bool zero_job(std::uintptr_t job) const{return zero_job(job,ticket_.owner);}

    void cohort_fail(CohortFailure reason)
    {if(cohort_result_.failure==CohortFailure::none)cohort_result_.failure=reason;}
    bool cancel_cohort()
    {
        cohort_result_.cancelled=true;cohort_fail(CohortFailure::cancelled);cohort_queued_=false;
        if(!cohort_collecting_)cohort_live_.store(false,std::memory_order_release);
        return cohort_collecting_;
    }
    bool cohort_valid(bool require_jobs,bool allow_committed_cancel=false)
    {
        if(cohort_result_.cancelled&&!allow_committed_cancel){cohort_fail(CohortFailure::cancelled);return false;}
        if(cohort_result_.failure!=CohortFailure::none&&
            !(allow_committed_cancel&&cohort_result_.failure==CohortFailure::cancelled))return false;
        if(!native_photo::strictly_frozen(base_)){cohort_fail(CohortFailure::not_frozen);return false;}
        if(require_jobs&&cohort_result_.collected!=cohort_ticket_.count)
        {cohort_fail(CohortFailure::incomplete_membership);return false;}
        for(std::size_t i=0;i<cohort_ticket_.count;++i)
        {
            if(!valid_owner(cohort_ticket_.owners[i])){cohort_fail(CohortFailure::invalid_owner);return false;}
            if(require_jobs)
            {
                const auto j=cohort_members_[i].job;std::uint8_t paused=0;
                if(!j||!writable(j,0x38)||!zero_job(j,cohort_ticket_.owners[i])||!read(j+0x14,paused)||paused!=1)
                {cohort_fail(CohortFailure::invalid_job);return false;}
            }
        }
        if(!cohort_ticket_.validate(cohort_ticket_.client,cohort_ticket_))
        {cohort_fail(CohortFailure::validation_rejected);return false;}
        return allow_committed_cancel||!cohort_result_.cancelled;
    }
    void collect_create(void *data,void *context)
    {
        const auto original=reinterpret_cast<Create>(originals_[0]);
        Guard guard(gate_);PhaseScope scope(*this,0);
        std::size_t index=cohort_ticket_.count;
        if(cohort_collecting_&&!cohort_publication_&&!cohort_result_.cancelled)
            for(std::size_t i=0;i<cohort_ticket_.count;++i)
                if(cohort_ticket_.owners[i].data==reinterpret_cast<std::uintptr_t>(data)){index=i;break;}
        std::uintptr_t job=0;std::uint8_t paused=0;
        const auto cursor=reinterpret_cast<std::uintptr_t>(context)+0x68;
        const bool candidate=index<cohort_ticket_.count&&read(cursor,job)&&writable(job,0x38)&&
            read(job+0x14,paused)&&paused==1;
        original(data,context);
        if(index==cohort_ticket_.count)return;
        if(cohort_members_[index].job){cohort_fail(CohortFailure::duplicate_job);return;}
        std::uintptr_t next=0;
        if(!candidate||!read(cursor,next)||next!=job+0x38||!zero_job(job,cohort_ticket_.owners[index]))
        {cohort_fail(CohortFailure::invalid_job);return;}
        for(std::size_t i=0;i<cohort_ticket_.count;++i)
            if(cohort_members_[i].job==job){cohort_fail(CohortFailure::duplicate_job);return;}
        cohort_members_[index]={job,0,0,paused};++cohort_result_.collected;
    }
    static void scheduler_hook(void *unused,std::uint32_t category,bool paused,void *context)
    {
        auto &r=*instance_;const auto original=reinterpret_cast<Scheduler>(r.originals_[5]);
        SchedulerPass pass{};auto *previous=tls_pass_;
        if(r.installed()&&r.cohort_live_.load(std::memory_order_acquire)&&!previous&&tls_runtime_!=&r&&category<9)
        {
            Guard guard(r.gate_);
            if(r.cohort_queued_)
            {
                r.cohort_queued_=false;r.cohort_collecting_=true;r.cohort_result_.category=category;
                ++r.cohort_result_.examined_passes;pass.runtime=&r;pass.paused=paused;
            }
        }
        // A nested scheduler is native pass-through and cannot contribute jobs
        // to its parent's cohort. Never hold gate_ across native worker waits.
        tls_pass_=&pass;
        original(unused,category,paused,context);
        tls_pass_=previous;
        if(!pass.runtime)return;
        Guard guard(r.gate_);PhaseScope scope(r,0);
        if(!r.cohort_result_.collected&&r.cohort_result_.failure==CohortFailure::none&&
            !r.cohort_result_.cancelled&&r.cohort_result_.examined_passes<9)
        {
            // The first category can be unrelated to this scene. Retry only
            // completely empty membership, never accumulate a partial cohort
            // across passes. Nine native passes bound a missing-actor request.
            r.cohort_members_={};r.cohort_publication_=false;r.cohort_collecting_=false;r.cohort_queued_=true;
            return;
        }
        if(!r.cohort_result_.collected)r.cohort_fail(CohortFailure::incomplete_membership);
        if(!r.cohort_publication_)r.cohort_fail(CohortFailure::missing_publication);
        if(r.cohort_result_.committed)
        {
            for(auto count:r.cohort_result_.completed)
                if(count!=r.cohort_ticket_.count)r.cohort_fail(CohortFailure::incomplete_phases);
            if(r.cohort_result_.began!=r.cohort_ticket_.count)r.cohort_fail(CohortFailure::incomplete_phases);
        }
        // All native waits returned. Discard every borrowed entry before the
        // client acknowledgment; no entry is dereferenced at scheduler return.
        r.cohort_members_={};r.cohort_collecting_=false;
        r.cohort_live_.store(false,std::memory_order_release);
        r.cohort_ticket_.after(r.cohort_ticket_.client,r.cohort_ticket_,r.cohort_result_);
    }
    static bool publisher_hook(void *batch,bool front)
    {
        auto &r=*instance_;
#if defined(_MSC_VER)
        const auto caller=reinterpret_cast<std::uintptr_t>(_ReturnAddress());
#else
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
#endif
        if(r.installed()&&r.cohort_live_.load(std::memory_order_acquire)&&tls_pass_&&
            tls_pass_->runtime==&r&&caller==r.base_+layout::first_publication_return&&tls_runtime_!=&r)
        {
            Guard guard(r.gate_);PhaseScope scope(r,0);
            if(!r.cohort_publication_)
            {
                r.cohort_publication_=true;
                if(r.cohort_result_.collected&&!tls_pass_->paused)r.cohort_fail(CohortFailure::not_frozen);
                if(r.cohort_result_.collected&&r.cohort_valid(true))
                {
                    r.cohort_result_.commit_started=true;
                    const bool committed=r.cohort_ticket_.commit(r.cohort_ticket_.client,r.cohort_ticket_);
                    if(!committed)
                        r.cohort_fail(CohortFailure::commit_rejected);
                    if(committed&&r.cohort_valid(true,true))
                    {
                        for(std::size_t i=0;i<r.cohort_ticket_.count;++i)
                            *reinterpret_cast<std::uint8_t *>(r.cohort_members_[i].job+0x14)=0;
                        r.cohort_result_.committed=true;
                    }
                }
            }
        }
        return reinterpret_cast<Publisher>(r.originals_[6])(batch,front);
    }
    bool invoke_cohort(std::uint32_t phase,void *job)
    {
        Guard guard(gate_);
        return invoke_cohort_locked(phase,job);
    }
    // The native phase tail can synchronously dispatch ready work before
    // returning (1A9141D / 1A929EC -> 15A850). The outer invocation
    // already owns gate_. Track entry separately from return and retain that
    // gate; never recursively acquire an SRW lock or invent completed work.
    bool invoke_cohort_locked(std::uint32_t phase,void *job)
    {
        if(!cohort_collecting_||!cohort_result_.committed)return false;
        const auto address=reinterpret_cast<std::uintptr_t>(job);
        std::size_t index=cohort_ticket_.count;
        for(std::size_t i=0;i<cohort_ticket_.count;++i)
            if(cohort_members_[i].job==address){index=i;break;}
        if(index==cohort_ticket_.count)return false;
        auto &member=cohort_members_[index];const auto &owner=cohort_ticket_.owners[index];
        const std::uint32_t expected=phase==1?0u:(phase==2?2u:6u);
        bool safe=member.entered==expected;
        if(!safe)cohort_fail(CohortFailure::phase_order);
        if(phase==1)
        {
            if(!valid_owner(owner)){cohort_fail(CohortFailure::invalid_owner);safe=false;}
            if(!native_photo::strictly_frozen(base_)){cohort_fail(CohortFailure::not_frozen);safe=false;}
            if(!zero_job(address,owner)){cohort_fail(CohortFailure::invalid_job);safe=false;}
            // Once the scene commit ran, cancellation cannot undo its new
            // controller times. Finish all still-safe selected decodes even if
            // Space stopped reverse; actual thaw/recycling suppresses the
            // unsafe member. Never silently leave a valid frozen subset stale.
            if(!safe)
                *reinterpret_cast<std::uint8_t *>(address+0x14)=member.original_pause;
        }
        member.entered|=1u<<phase;
        PhaseScope scope(*this,phase);
        auto *previous_member=tls_cohort_member_;tls_cohort_member_=safe?&member:nullptr;
        if(safe)tls_observation_=CohortObservation{owner,cohort_ticket_.client,cohort_ticket_.epoch,cohort_ticket_.serial,phase};
        reinterpret_cast<Job>(originals_[phase])(job);
        tls_cohort_member_=previous_member;
        if(!(member.phases&(1u<<phase)))++cohort_result_.completed[phase-1];
        member.phases|=1u<<phase;
        if(phase==3)member.job=0; // Native storage may now have been reclaimed.
        return true;
    }
    static void create_hook(void *data,void *context)
    {
        auto &r=*instance_;const auto original=reinterpret_cast<Create>(r.originals_[0]);
        if(tls_runtime_==&r){original(data,context);return;}
        if(r.installed()&&r.cohort_live_.load(std::memory_order_acquire)&&tls_pass_&&
            tls_pass_->runtime==&r&&tls_runtime_!=&r)
        {r.collect_create(data,context);return;}
        if(!r.installed()||r.target_data_.load(std::memory_order_acquire)!=reinterpret_cast<std::uintptr_t>(data))
        {original(data,context);return;}
        Guard guard(r.gate_);
        PhaseScope scope(r,0);
        std::uintptr_t job=0;std::uint8_t paused=0;
        const bool candidate=r.queued_&&!r.cancelled_&&!r.active_job_.load()&&r.valid_owner(r.ticket_.owner)&&
            native_photo::strictly_frozen(r.base_)&&r.ticket_.validate(r.ticket_.client,r.ticket_)&&
            read(reinterpret_cast<std::uintptr_t>(context)+0x68,job)&&writable(job,0x38)&&
            read(job+0x14,paused)&&paused==1;
        original(data,context);
        if(!candidate||!r.zero_job(job))return;
        if(r.cancelled_)
        {
            r.ticket_.after(r.ticket_.client,r.ticket_,{0,0,false,true});
            return;
        }
        if(!r.ticket_.prepare(r.ticket_.client,r.ticket_))
        {
            r.queued_=false;r.target_data_.store(0,std::memory_order_release);
            r.ticket_.after(r.ticket_.client,r.ticket_,{0,0,false,r.cancelled_});
            return;
        }
        if(r.cancelled_||!r.valid_owner(r.ticket_.owner)||!native_photo::strictly_frozen(r.base_)||!r.zero_job(job))
        {
            r.queued_=false;r.target_data_.store(0,std::memory_order_release);
            r.ticket_.after(r.ticket_.client,r.ticket_,{0,0,false,true});
            return;
        }
        *reinterpret_cast<std::uint8_t *>(job+0x14)=0;
        r.queued_=false;r.original_pause_=paused;r.target_data_.store(0);
        r.active_job_.store(job,std::memory_order_release);
    }
    static void first_hook(void *job){instance_->invoke(1,job);}
    static void second_hook(void *job){instance_->invoke(2,job);}
    static void third_hook(void *job){instance_->invoke(3,job);}
    void invoke(std::uint32_t phase,void *job)
    {
        const auto original=reinterpret_cast<Job>(originals_[phase]);
        const auto address=reinterpret_cast<std::uintptr_t>(job);
        if(tls_runtime_==this)
        {
            // Ready-work dispatch may pass through a foreign job, whose TLS
            // observer is deliberately cleared. Validate the selected job's
            // own entry order, not the identity/phase of the immediate caller.
            // This gate is already owned throughout that native call stack.
            if(cohort_collecting_)
                for(std::size_t i=0;i<cohort_ticket_.count;++i)
                    if(cohort_members_[i].job==address)
                    {
                        const auto &member=cohort_members_[i];
                        const auto expected=phase==1?0u:(phase==2?2u:6u);
                        if(member.entered==expected&&(phase==1||member.began)&&
                            invoke_cohort_locked(phase,job))return;
                        if(!cohort_result_.rejected_phase)
                        {
                            cohort_result_.rejected_phase=static_cast<std::uint8_t>(phase);
                            cohort_result_.outer_phase=static_cast<std::uint8_t>(tls_phase_);
                            cohort_result_.entered_phases=static_cast<std::uint8_t>(member.entered);
                            cohort_result_.returned_phases=static_cast<std::uint8_t>(member.phases);
                        }
                        cohort_fail(CohortFailure::reentrant_job);break;
                    }
            // Unselected work and rejected recursion retain native cleanup,
            // without borrowing the outer selected member's observer identity.
            PhaseScope scope(*this,0);
            auto *previous_member=tls_cohort_member_;tls_cohort_member_=nullptr;
            original(job);tls_cohort_member_=previous_member;return;
        }
        if(installed()&&cohort_live_.load(std::memory_order_acquire)&&invoke_cohort(phase,job))return;
        if(!installed()||active_job_.load(std::memory_order_acquire)!=address){original(job);return;}
        Guard guard(gate_);
        if(active_job_.load()!=address){original(job);return;}
        const std::uint32_t expected_phases=phase==1?0u:(phase==2?2u:6u);
        if(phases_!=expected_phases)
        {
            cancelled_=true;
            if(!began_)*reinterpret_cast<std::uint8_t *>(address+0x14)=original_pause_;
        }
        if(phase==1&&(cancelled_||!valid_owner(ticket_.owner)||!native_photo::strictly_frozen(base_)||
            !zero_job(address)||!ticket_.validate(ticket_.client,ticket_)))
        {cancelled_=true;*reinterpret_cast<std::uint8_t *>(address+0x14)=original_pause_;}
        PhaseScope scope(*this,phase);
        original(job);
        phases_|=1u<<phase;
        ticket_.after(ticket_.client,ticket_,{phase,phases_,began_,cancelled_});
        // Do not dereference the native entry after the final job returns.
        if(phase==3)active_job_.store(0,std::memory_order_release);
    }
    static void begin_hook(void *animation,float dt)
    {
        auto &r=*instance_;
#if defined(_MSC_VER)
        const auto caller=reinterpret_cast<std::uintptr_t>(_ReturnAddress());
#else
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
#endif
        if(r.installed()&&tls_runtime_==&r&&tls_cohort_member_&&!tls_cohort_member_->began&&dt==0&&
            caller==r.base_+0x1A91242)
        {
            std::uintptr_t actual=0;
            if(read(tls_cohort_member_->job,actual)&&actual==reinterpret_cast<std::uintptr_t>(animation))
            {tls_cohort_member_->began=true;++r.cohort_result_.began;}
        }
        if(r.installed()&&tls_runtime_==&r&&!tls_cohort_member_&&tls_phase_==1&&!r.cancelled_&&!r.began_&&
            animation==reinterpret_cast<void *>(r.ticket_.owner.animation)&&dt==0&&
            caller==r.base_+0x1A91242)
        {
            r.began_=true;
            r.ticket_.begin(r.ticket_.client,r.ticket_);
        }
        reinterpret_cast<Begin>(r.originals_[4])(animation,dt);
    }
    void *target(std::size_t i)const{return reinterpret_cast<void *>(base_+layout::signatures[i].rva);}
    bool fail(const char *reason){error_=reason;return false;}
    bool rollback(const char *reason)
    {
        ready_.store(false,std::memory_order_release);
        for(std::size_t i=0;i<originals_.size();++i)MH_QueueDisableHook(target(i));
        MH_ApplyQueued();for(std::size_t i=0;i<originals_.size();++i)MH_DisableHook(target(i));
        // A failed activation may have exposed a pass-through detour. Keep all
        // trampolines and the pinned owner alive even after native bytes restore.
        return fail(reason);
    }
    inline static Runtime *instance_=nullptr;
    inline static thread_local Runtime *tls_runtime_=nullptr;
    inline static thread_local std::uint32_t tls_phase_=0;
    inline static thread_local SchedulerPass *tls_pass_=nullptr;
    inline static thread_local CohortMember *tls_cohort_member_=nullptr;
    inline static thread_local std::optional<CohortObservation> tls_observation_{};
    mutable SRWLOCK gate_=SRWLOCK_INIT;
    std::atomic<bool> ready_{false};std::atomic<std::uintptr_t> target_data_{0},active_job_{0};
    std::array<void *,7> originals_{};
    std::atomic<bool> cohort_live_{false};
    CohortTicket cohort_ticket_{};CohortCompletion cohort_result_{};
    std::array<CohortMember,maximum_cohort> cohort_members_{};
    bool cohort_queued_=false,cohort_collecting_=false,cohort_publication_=false;
    std::uintptr_t base_=0;Ticket ticket_{};
    std::uint32_t phases_=0;std::uint8_t original_pause_=1;
    bool attempted_=false,queued_=false,cancelled_=false,began_=false;
    const char *error_="Frozen character refresh is not installed.";
};
}
