#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>
#include <atomic>
#include <cstring>
#include <limits>
#include "cinematic_state.hpp"
#include "cloth_pose_runtime.hpp"
#include "character_transform.hpp"
#include "native_character_refresh.hpp"
#include "native_player_placement_layout.hpp"
#include "player_placement_policy.hpp"

namespace native_player_placement
{
struct OwnerIdentity
{
    std::uintptr_t indirect=0,player=0,animation=0,data=0,skeleton=0,hierarchy=0;
    std::uint32_t generation=0;
    bool operator==(const OwnerIdentity &) const=default;
};
struct Snapshot
{
    bool installed=false,available=false,pending=false;
    Status status=Status::unavailable;
    std::uint64_t epoch=0,ticket=0;
    Vec4 requested{},destination{},observed{};
    std::uint32_t phases=0;
    character_transform::Controls controls{};
    bool transformed=false,restore_on_resume=true;
};

// Whole-figure photo transform. UI calls only copy intent. Native Photo Update
// copies the complete parent/attachment inventory, then refreshes each owner in
// its own native category, parent first. A guarded root setter supplies the same object matrix
// to every matching member without touching pose, expression or animation data.
// Gameplay commits the actor Locator on release. Cutscenes leave it untouched.
class Runtime
{
public:
    using Matrix=character_transform::Matrix;
    using Controls=character_transform::Controls;
    bool install(std::uintptr_t base,std::size_t size,cloth_pose::Runtime *cloth)
    {
        if(attempted_)return installed()&&base_==base&&cloth_==cloth;
        attempted_=true;
        if(instance_||!base||!cloth||size<0x6C66498||base>std::numeric_limits<std::uintptr_t>::max()-size)
            return fail("Character transform image or attachment service is invalid.");
        for(const auto &s:layout::signatures)
        {
            std::array<std::uint8_t,24> bytes{};
            if(s.rva>size||s.bytes.size()>size-s.rva||!executable(base+s.rva,s.bytes.size())||
                !read(base+s.rva,bytes)||bytes!=s.bytes)return fail("Character transform native signature differs.");
        }
        base_=base;cloth_=cloth;
        if(!refresh_.install(base,size))return fail(refresh_.error());
        if(MH_CreateHook(reinterpret_cast<void *>(base+layout::set_matrix),reinterpret_cast<void *>(&matrix_hook),
            reinterpret_cast<void **>(&set_matrix_))!=MH_OK)return fail("Character root hook could not be prepared.");
        instance_=this;
        if(MH_EnableHook(reinterpret_cast<void *>(base+layout::set_matrix))!=MH_OK)
        {
            MH_DisableHook(reinterpret_cast<void *>(base+layout::set_matrix));
            // A partial activation can have entered the pass-through detour.
            // Retain its pinned owner and trampoline, as the shared service does.
            return fail("Character root hook could not be enabled.");
        }
        ready_.store(true,std::memory_order_release);error_=nullptr;return true;
    }
    bool installed() const{return ready_.load(std::memory_order_acquire);}
    const char *error() const{return error_;}
    native_character_refresh::Runtime &refresh_service(){return refresh_;}

    void synchronize(const OwnerIdentity &owner,std::uint64_t epoch,bool (*allowed)())
    {
        if(!installed())return;
        bool invalidate=false;
        {
            Guard lock(gate_);if(allowed&&!allowed())return;
            invalidate=owner!=owner_||epoch!=epoch_||!epoch||!validate_owner(owner)||!frozen();
        }
        if(invalidate)
        {
            refresh_.cancel(this);
            if(cloth_)cloth_->cancel_native_seek(this);
        }
        bool prepare=false,prepare_member=false;
        std::uint64_t finish_epoch=0,finish_serial=0;
        {
            Guard lock(gate_);if(allowed&&!allowed())return;
            if(invalidate)
            {
                active_.store(false,std::memory_order_release);pending_=false;changed_=false;
                controls_={};applied_={};baseline_ready_=false;members_={};member_count_=0;
                status_=Status::unavailable;next_member_=false;parent_finished_=0;
            }
            owner_=owner;epoch_=epoch;available_=epoch&&validate_owner(owner)&&frozen();
            if(available_&&!baseline_ready_)
            {
                baseline_ready_=read(owner.data+0x1C0,baseline_)&&character_transform::valid(baseline_)&&
                    root_rotation(baseline_,baseline_rotation_);
                available_=baseline_ready_;target_=baseline_;
                // Unknown cinematic publication conservatively retains the
                // original placement; it never disables photo positioning.
                const auto cinematic=cinematic_state::read_active(base_);
                restore_on_resume_=!cinematic||*cinematic;
            }
            if(available_&&status_==Status::unavailable)status_=Status::idle;
            if(pending_&&completed_serial_==ticket_)pending_=false;
            prepare=available_&&changed_&&!pending_;
            prepare_member=available_&&pending_&&next_member_;
            if(parent_finished_==ticket_&&parent_finished_)
            {finish_epoch=epoch_;finish_serial=parent_finished_;}
        }
        if(cloth_&&finish_serial)cloth_->finish_native_seek(finish_epoch,finish_serial);
        if(prepare_member)queue_member(allowed);
        else if(prepare)queue_update(allowed);
    }

    bool request(Vec4 position,std::uint64_t epoch)
    {
        if(!finite(position))return false;
        Guard lock(gate_);
        if(!available_||epoch!=epoch_||!baseline_ready_)return false;
        auto candidate=controls_;
        candidate.translation={position.x-baseline_.values[12],position.y-baseline_.values[13],position.z-baseline_.values[14]};
        return accept(candidate);
    }
    bool request_controls(const Controls &value,std::uint64_t epoch,bool refresh=false)
    {
        Guard lock(gate_);
        return available_&&epoch==epoch_&&baseline_ready_&&accept(value,refresh);
    }
    bool request_reattach(std::uint64_t epoch)
    {
        Guard lock(gate_);
        return available_&&epoch==epoch_&&baseline_ready_&&accept(controls_,true);
    }
    // Native Photo release boundary, before clocks advance. Service cancellation
    // waits for current consumers, then the root gate drains its own setters.
    // No pose release callback is invoked by any movement request.
    void release()
    {
        refresh_.cancel(this);
        if(cloth_)cloth_->cancel_native_seek(this);
        Guard lock(gate_);
        const bool owned=active_.exchange(false,std::memory_order_acq_rel)&&validate_owner(owner_);
        if(owned)
        {
            const bool committed=!restore_on_resume_&&frozen()&&commit_locator();
            const auto &root=committed?target_:baseline_;
            for(std::size_t i=0;i<member_count_;++i)
                if(valid_member(members_[i]))set_matrix_(reinterpret_cast<void *>(members_[i].data),&root,false);
        }
        available_=false;pending_=false;changed_=false;baseline_ready_=false;
        controls_={};applied_={};member_count_=0;next_member_=false;parent_finished_=0;status_=Status::cancelled;
    }
    Snapshot snapshot() const
    {
        Guard lock(gate_);
        Matrix requested=baseline_;character_transform::compose(baseline_,controls_,requested);
        auto point=[](const Matrix &m){return Vec4{m.values[12],m.values[13],m.values[14],0};};
        return {installed(),available_,pending_||changed_,status_,epoch_,ticket_,
            point(requested),point(target_),observed_,phases_,controls_,active_.load(),restore_on_resume_};
    }
private:
    friend struct PublicationTestAccess;
    friend struct RuntimeTestAccess;
    struct Guard
    {
        SRWLOCK &lock;explicit Guard(SRWLOCK &l):lock(l){AcquireSRWLockExclusive(&lock);}
        ~Guard(){ReleaseSRWLockExclusive(&lock);}
    };
    using SetMatrix=void (*)(void *,const Matrix *,bool);
    using Identity=native_character_refresh::Identity;
    template<class T>static bool read(std::uintptr_t at,T &out){return native_photo::read(at,out);}
    static bool executable(std::uintptr_t at,std::size_t count)
    {
        MEMORY_BASIC_INFORMATION m{};
        if(VirtualQuery(reinterpret_cast<void *>(at),&m,sizeof(m))!=sizeof(m)||m.State!=MEM_COMMIT||
            (m.Protect&(PAGE_NOACCESS|PAGE_GUARD)))return false;
        const auto access=m.Protect&255;const auto start=reinterpret_cast<std::uintptr_t>(m.BaseAddress);
        return (access==PAGE_EXECUTE_READ||access==PAGE_EXECUTE_READWRITE||access==PAGE_EXECUTE_WRITECOPY)&&
            at>=start&&at-start<=m.RegionSize&&count<=m.RegionSize-(at-start);
    }
    bool frozen() const{return native_photo::strictly_frozen(base_);}
    bool valid_member(const Identity &o) const
    {
        std::uintptr_t value=0;std::uint32_t generation=0;
        return o.actor&&o.generation&&read(o.indirect+8,value)&&value==o.actor&&
            read(o.actor+0xBC,generation)&&generation==o.generation&&
            read(o.actor+0x1A0,value)&&value==o.animation&&read(o.animation+0x20,value)&&value==o.data&&
            read(o.data+0x10,value)&&value==o.animation&&read(o.data+0x1A8,value)&&value==o.indirect&&
            read(o.data+0x1B0,generation)&&generation==o.generation;
    }
    bool validate_owner(const OwnerIdentity &o) const
    {
        std::uintptr_t value=0;std::uint32_t generation=0,type=0,id=0;
        return valid_member({o.indirect,o.player,o.animation,o.data,o.generation})&&
            read(base_+0x3EEBE80,value)&&value==o.indirect&&read(base_+0x3EEBE88,generation)&&generation==o.generation&&
            read(o.player,value)&&value==base_+0x2A4BFE8&&read(o.player+0x170,type)&&type==0x3F334972&&
            read(o.data+0x18,value)&&value==o.skeleton&&read(o.skeleton+0x40,value)&&value==o.hierarchy&&
            read(o.data+0x20,value)&&value==o.hierarchy&&read(o.hierarchy+4,id)&&id==0x4B0F5DE3;
    }
    bool accept(const Controls &value,bool refresh=false)
    {
        Matrix result{};
        if(!character_transform::compose(baseline_,value,result)){status_=Status::invalid_target;return false;}
        // A refused/partial refresh must be retryable without changing the
        // requested coordinates (including pressing the camera button again).
        if(!refresh&&value==controls_&&status_!=Status::rejected&&status_!=Status::incomplete)return true;
        controls_=value;changed_=true;status_=Status::queued;return true;
    }
    void queue_update(bool (*allowed)())
    {
        native_character_refresh::CohortTicket ticket{};
        cloth_pose::NativeInventory inventory{};
        cloth_pose::Owner parent{};
        {
            Guard lock(gate_);if((allowed&&!allowed())||!available_||pending_||!changed_||!frozen()||!validate_owner(owner_))return;
            if(ticket_==std::numeric_limits<std::uint64_t>::max()){status_=Status::rejected;changed_=false;return;}
            auto reader=[](std::uintptr_t at,auto &value){return read(at,value);};
            parent={owner_.player,owner_.data,owner_.hierarchy,owner_.generation};
            if(!cloth_pose::read_native_inventory(base_,parent,reader,inventory))
            {status_=Status::rejected;changed_=false;return;}
            ticket.owners[0]={owner_.indirect,owner_.player,owner_.animation,owner_.data,owner_.generation};ticket.count=1;
            for(std::size_t i=0;i<inventory.children.size();++i)if(inventory.mask&(1u<<i))
            {
                const auto &child=inventory.children[i];Identity identity{};
                identity.actor=child.process;identity.data=child.data;identity.generation=child.generation;
                Matrix root{};
                if(!read(child.data+0x10,identity.animation)||!read(child.data+0x1A8,identity.indirect)||!valid_member(identity)||
                    !read(child.data+0x1C0,root)||!character_transform::valid(root))
                {status_=Status::rejected;changed_=false;return;}
                ticket.owners[ticket.count++]=identity;
            }
            queued_controls_=controls_;character_transform::compose(baseline_,queued_controls_,queued_root_);
            ticket.epoch=epoch_;ticket.serial=++ticket_;ticket.client=this;
            ticket.validate=&validate_ticket;ticket.commit=&commit_ticket;ticket.after=&after_ticket;
            queued_count_=ticket.count;queued_members_={};
            for(std::size_t i=0;i<queued_count_;++i)queued_members_[i]=ticket.owners[i];
            refresh_index_=0;completed_members_=0;next_member_=false;parent_finished_=0;
            // Attachments have different native scheduler categories. A job
            // pointer must never cross categories. Refresh one exact owner per
            // publication, parent first, preserving copied identities only.
            ticket.count=1;
            pending_=true;changed_=false;phases_=0;
        }
        // Attachment arming uses its existing bounded native reset path. This
        // runs on Photo Update with no service/root/body/facial gate held.
        const bool armed=cloth_&&cloth_->prepare_character_move(parent,this,ticket.epoch,ticket.serial,allowed);
        const bool accepted=armed&&refresh_.queue_cohort(ticket);
        if(armed&&!accepted)cloth_->cancel_native_seek(this);
        Guard lock(gate_);
        if(ticket.serial==ticket_&&!accepted){pending_=false;status_=Status::rejected;}
    }
    void queue_member(bool (*allowed)())
    {
        native_character_refresh::CohortTicket ticket{};
        {
            Guard lock(gate_);
            if((allowed&&!allowed())||!pending_||!next_member_||refresh_index_>=queued_count_)return;
            ticket.owners[0]=queued_members_[refresh_index_];ticket.count=1;
            ticket.epoch=epoch_;ticket.serial=ticket_;ticket.client=this;
            ticket.validate=&validate_ticket;ticket.commit=&commit_ticket;ticket.after=&after_ticket;
            next_member_=false;
        }
        const bool accepted=refresh_.queue_cohort(ticket);
        Guard lock(gate_);
        if(!accepted&&ticket.serial==ticket_)
        {completed_serial_=ticket_;pending_=false;status_=Status::incomplete;}
    }
    bool matches(const native_character_refresh::CohortTicket &t) const
    {
        return t.count==1&&refresh_index_<queued_count_&&t.owners[0]==queued_members_[refresh_index_];
    }
    static bool validate_ticket(void *client,const native_character_refresh::CohortTicket &t)
    {
        auto &r=*static_cast<Runtime *>(client);Guard lock(r.gate_);
        return r.pending_&&r.ticket_==t.serial&&r.epoch_==t.epoch&&r.available_&&r.matches(t)&&r.frozen()&&r.validate_owner(r.owner_);
    }
    static bool commit_ticket(void *client,const native_character_refresh::CohortTicket &t)
    {
        auto &r=*static_cast<Runtime *>(client);Guard lock(r.gate_);
        if(!r.pending_||r.ticket_!=t.serial||r.epoch_!=t.epoch||!r.frozen()||!r.validate_owner(r.owner_)||
            !r.matches(t))return false;
        for(std::size_t i=0;i<r.queued_count_;++i)if(!r.valid_member(r.queued_members_[i]))return false;
        if(r.refresh_index_==0)
        {
            r.member_count_=r.queued_count_;r.members_=r.queued_members_;
            r.target_=r.queued_root_;r.applied_=r.queued_controls_;
            r.active_.store(true,std::memory_order_release);
        }
        r.set_matrix_(reinterpret_cast<void *>(t.owners[0].data),&r.target_,false);
        r.status_=Status::dispatched;return true;
    }
    static void after_ticket(void *client,const native_character_refresh::CohortTicket &t,native_character_refresh::CohortCompletion c)
    {
        auto &r=*static_cast<Runtime *>(client);Guard lock(r.gate_);
        if(t.serial!=r.ticket_||t.epoch!=r.epoch_)return;
        if(!r.matches(t))return;
        r.phases_=0;
        for(unsigned i=0;i<3;++i)if(c.completed[i]==t.count)r.phases_|=1u<<(i+1);
        Matrix root{};
        bool complete=c.committed&&!c.cancelled&&c.failure==native_character_refresh::CohortFailure::none&&
            r.phases_==14&&r.validate_owner(r.owner_)&&r.valid_member(t.owners[0])&&
            read(t.owners[0].data+0x1C0,root)&&root==r.target_;
        if(complete)
        {
            r.completed_members_|=1u<<r.refresh_index_;
            if(r.refresh_index_==0)r.parent_finished_=t.serial;
            if(++r.refresh_index_<r.queued_count_)
            {r.next_member_=true;r.status_=Status::dispatched;return;}
            for(std::size_t i=0;complete&&i<r.member_count_;++i)
                complete=r.valid_member(r.members_[i])&&read(r.members_[i].data+0x1C0,root)&&root==r.target_;
        }
        r.completed_serial_=t.serial;
        if(complete)r.observed_={root.values[12],root.values[13],root.values[14],0};
        r.status_=complete?Status::completed:Status::incomplete;
    }
    static void matrix_hook(void *data,const Matrix *input,bool update_cache)
    {
        auto &r=*instance_;
        if(!r.active_.load(std::memory_order_acquire)){r.set_matrix_(data,input,update_cache);return;}
        Guard lock(r.gate_);
        const Matrix *chosen=input;
        if(r.active_.load())
            for(std::size_t i=0;i<r.member_count_;++i)
                // Most setters belong to other actors. Avoid native owner and
                // clock reads until this is one of our four exact data objects.
                if(r.members_[i].data==reinterpret_cast<std::uintptr_t>(data)&&
                    r.frozen()&&r.validate_owner(r.owner_)&&r.valid_member(r.members_[i]))
                {chosen=&r.target_;break;}
        r.set_matrix_(data,chosen,update_cache);
    }
    static bool root_rotation(const Matrix &matrix,free_camera::Quaternion &out)
    {
        // Reuse the tested affine decomposition; translation is irrelevant to
        // orientation and may be anywhere the finite position controls permit.
        cloth_pose::Affine affine{};body_pose::JointParams joint{};
        for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)
            affine.values[row*4+col]=matrix.values[col*4+row];
        if(!cloth_pose::affine_joint(affine,joint))return false;
        out={joint.values[4],joint.values[5],joint.values[6],joint.values[7]};return true;
    }
    bool commit_locator()
    {
        const Vec4 position{target_.values[12],target_.values[13],target_.values[14],1};
        // The captured object matrix already includes its native parent frame.
        // Native setters refresh that frame and convert world values to local.
        const auto q=free_camera::normalized(free_camera::multiply(character_transform::orientation(applied_),baseline_rotation_));
        const Vec4 rotation{q.x,q.y,q.z,q.w};
        auto *locator=reinterpret_cast<void *>(owner_.player+0x100);
        reinterpret_cast<void (*)(void *,const Vec4 *)>(base_+layout::set_position)(locator,&position);
        reinterpret_cast<void (*)(void *,const Vec4 *)>(base_+layout::set_rotation)(locator,&rotation);
        reinterpret_cast<void (*)(void *)>(base_+layout::publish_player)(reinterpret_cast<void *>(owner_.player));
        return true;
    }
    bool fail(const char *message){error_=message;return false;}
    inline static Runtime *instance_=nullptr;
    mutable SRWLOCK gate_=SRWLOCK_INIT;
    native_character_refresh::Runtime refresh_;
    std::atomic<bool> ready_{false},active_{false};
    std::uintptr_t base_=0;cloth_pose::Runtime *cloth_=nullptr;SetMatrix set_matrix_=nullptr;
    OwnerIdentity owner_{};std::uint64_t epoch_=0,ticket_=0,completed_serial_=0;
    std::array<Identity,1+cloth_pose::mapping::rigs.size()> members_{};std::size_t member_count_=0;
    std::array<Identity,1+cloth_pose::mapping::rigs.size()> queued_members_{};std::size_t queued_count_=0,refresh_index_=0;
    std::uint32_t completed_members_=0;std::uint64_t parent_finished_=0;bool next_member_=false;
    Matrix baseline_{},target_{},queued_root_{};
    free_camera::Quaternion baseline_rotation_{0,0,0,1};
    Controls controls_{},applied_{},queued_controls_{};Vec4 observed_{};
    Status status_=Status::unavailable;std::uint32_t phases_=0;
    bool attempted_=false,available_=false,pending_=false,changed_=false,baseline_ready_=false,restore_on_resume_=true;
    const char *error_="Character position controls are not installed.";
};
}
