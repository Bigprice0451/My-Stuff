#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "cloth_pose_followers.hpp"
#include "native_cloth_stepper.hpp"
#include "native_cloth_inventory.hpp"
#include "native_character_refresh.hpp"
#include "pose_editor_surface_visibility.hpp"

namespace cloth_pose
{
// Native hierarchy output is three affine rows plus a separate scale vector,
// not a Mat44. Native OutputWorld (217B8A0 -> 218AC90) scales columns 0..2;
// translation is the unscaled W component of each of the first three rows.
struct alignas(16) SolvedJoint { float values[16]{}; };
static_assert(sizeof(SolvedJoint) == 64);

class Runtime
{
public:
    enum class NativeSeekState : std::uint8_t { idle, pending, ready, failed };
    struct NativeSeekStatus
    {
        NativeSeekState state=NativeSeekState::idle;
        std::uint64_t epoch=0,serial=0;
        std::uint32_t expected_children=0,captured_children=0,reset_children=0,parent_segments=0;
        bool decoded=false;
    };
    struct Snapshot
    {
        bool active = false;
        std::uint32_t epoch = 0, segment_mask = 0;
        int pose = -1;
        std::uint64_t captured = 0, rejected = 0;
        SolvedJoint root{}, head{};
        std::uint64_t verified_base = 0, followers_applied = 0, followers_rejected = 0;
        std::uint32_t child_mask = 0;
    };

    // Register observe_hierarchy with the shared native 217B630 hook. This
    // component never installs a second detour at that address.
    bool initialize(std::uintptr_t base = 0)
    {
        if (instance_ && instance_ != this) return false;
        instance_ = this;
        base_ = base;
        return true;
    }
    bool install_physics(std::uintptr_t base,std::size_t size)
    {
        if(base_ && base_!=base) return false;
        base_=base;
        const bool installed=stepper_.install(base,size);
        if(installed&&accessories_.install(base,size))stepper_.set_accessories(&accessories_);
        return installed;
    }
    accessory::Runtime &accessories(){return accessories_;}
    NativeStepper::Snapshot physics_snapshot() { return stepper_.snapshot(); }

    // Position changes preserve the body/editor/expression selections. Imported
    // poses already supply parent and follower anchors. An untouched game pose
    // uses the same captured-native attachment path as a frozen cinematic seek.
    bool prepare_character_move(const Owner &owner,void *client,std::uint64_t epoch,std::uint64_t serial,
                                bool (*publication_allowed)())
    {
        AcquireSRWLockExclusive(&lock_);
        if(publication_allowed&&!publication_allowed())
        {ReleaseSRWLockExclusive(&lock_);return false;}
        const bool custom=pose_>=0;
        const bool matched=!custom||owner_==owner;
        if(custom&&matched)
        {
            present_.fill(false);segment_mask_=0;verified_=false;
        }
        ReleaseSRWLockExclusive(&lock_);
        if(!matched)return false;
        if(!custom)return arm_native_seek(owner,client,epoch,serial,publication_allowed);
        stepper_.release();stepper_.defer_local_time(false);
        return !publication_allowed||publication_allowed();
    }

    // Owner-thread only, outside service/body/facial gates. All source data is
    // copied before a seek can commit; failure performs no native work.
    bool arm_native_seek(const Owner &owner,void *client,std::uint64_t epoch,std::uint64_t serial,
                         bool (*publication_allowed)())
    {
        if(!base_||!client||!epoch||!serial||!stepper_.snapshot().installed||!native_photo::strictly_frozen(base_))return false;
        NativeInventory inventory{};
        auto reader=[](std::uintptr_t at,auto &value){return read(at,value);};
        if(!read_native_inventory(base_,owner,reader,inventory))return false;
        AcquireSRWLockExclusive(&lock_);
        if(publication_allowed && !publication_allowed())
        {ReleaseSRWLockExclusive(&lock_);return false;}
        const bool available=pose_<0;
        if(available) { native_.clear();root_pointer_.store(0);hierarchy_pointer_.store(0); }
        ReleaseSRWLockExclusive(&lock_);
        if(!available)return false;
        stepper_.release();stepper_.defer_local_time(false);
        AcquireSRWLockExclusive(&lock_);
        if((publication_allowed && !publication_allowed())||pose_>=0||!native_photo::strictly_frozen(base_))
        {ReleaseSRWLockExclusive(&lock_);return false;}
        native_.owner=owner;native_.inventory=inventory;native_.client=client;
        if(!capture_native_baselines()||!native_owner_valid()||!native_photo::strictly_frozen(base_))
        {
            native_.clear();ReleaseSRWLockExclusive(&lock_);return false;
        }
        for(std::size_t i=0;i<mapping::rigs.size();++i)if(inventory.mask&(1u<<i))
        {
            native_.child_baselines[i]=native_.candidate_baselines[i];
            native_.baseline_history[i]=native_.candidate_history[i];
        }
        native_.status={NativeSeekState::pending,epoch,serial,inventory.mask,0,0,0,false};
        native_.started=GetTickCount64();
        root_pointer_.store(owner.data+0x1C0,std::memory_order_release);
        hierarchy_pointer_.store(owner.hierarchy,std::memory_order_release);
        ReleaseSRWLockExclusive(&lock_);return true;
    }

    // Called only after the shared service confirms every cohort job returned.
    // This seals the captured native parent segments; no job pointer is kept.
    bool finish_native_seek(std::uint64_t epoch,std::uint64_t serial)
    {
        AcquireSRWLockExclusive(&lock_);
        bool failed=false;
        bool valid=(native_.status.state==NativeSeekState::pending||native_.status.state==NativeSeekState::ready)&&native_.status.epoch==epoch&&
            native_.status.serial==serial&&native_.present[0]&&native_.present[44]&&native_.capture_phase;
        if(valid&&!native_.status.decoded)
        {
            NativeInventory current{};
            auto reader=[](std::uintptr_t at,auto &value){return read(at,value);};
            valid=read_native_inventory(base_,native_.owner,reader,current)&&current==native_.inventory;
            if(valid)native_.status.decoded=true;
            else {native_.status.state=NativeSeekState::failed;failed=true;root_pointer_.store(0);hierarchy_pointer_.store(0);}
        }
        ReleaseSRWLockExclusive(&lock_);
        if(failed)stepper_.release();
        return valid;
    }

    NativeSeekStatus native_seek_status()
    {
        AcquireSRWLockExclusive(&lock_);
        bool failed=false;
        if(native_.status.state==NativeSeekState::pending||native_.status.state==NativeSeekState::ready)
        {
            failed=!native_photo::strictly_frozen(base_)||!native_owner_valid()||
                (native_.status.state==NativeSeekState::pending&&GetTickCount64()-native_.started>5000);
            if(!failed&&native_.status.decoded)
            {
                native_.status.reset_children=0;
                for(std::size_t i=0;i<mapping::rigs.size();++i)if(native_.inventory.mask&(1u<<i))
                    if(stepper_.reset_acknowledged(i,native_ticket(i)))native_.status.reset_children|=1u<<i;
                if(native_.status.captured_children==native_.inventory.mask&&native_.status.reset_children==native_.inventory.mask)
                {
                    if(native_.status.state==NativeSeekState::pending)
                    {
                        NativeInventory current{};
                        auto reader=[](std::uintptr_t at,auto &value){return read(at,value);};
                        failed=!read_native_inventory(base_,native_.owner,reader,current)||current!=native_.inventory;
                        if(!failed)native_.status.state=NativeSeekState::ready;
                    }
                }
                else if(native_.status.state==NativeSeekState::ready)failed=true;
            }
            if(failed)
            {
                native_.status.state=NativeSeekState::failed;
                if(pose_<0){root_pointer_.store(0);hierarchy_pointer_.store(0);}
            }
        }
        const auto out=native_.status;ReleaseSRWLockExclusive(&lock_);
        if(failed)stepper_.release();
        return out;
    }

    void cancel_native_seek(void *client=nullptr)
    {
        AcquireSRWLockExclusive(&lock_);
        if(client&&native_.client!=client){ReleaseSRWLockExclusive(&lock_);return;}
        const bool active=native_.status.state!=NativeSeekState::idle;
        native_.clear();
        if(pose_<0){root_pointer_.store(0);hierarchy_pointer_.store(0);}
        ReleaseSRWLockExclusive(&lock_);
        if(active){stepper_.release();stepper_.defer_local_time(false);}
    }

    // The native Photo update owns publication. Call after the body gate is
    // released, using its validated Chloe identity and actual frozen state.
    // The required check is nonblocking; the host serializes its publishers
    // with callback Scope and revokes them before beginning release. Explicit
    // nullptr is only for core callers that provide their own lifetime boundary.
    void synchronize(bool active, const Owner &owner, std::uint32_t epoch, int pose,
                     bool (*publication_allowed)())
    {
        AcquireSRWLockExclusive(&lock_);
        if(publication_allowed && !publication_allowed())
        {ReleaseSRWLockExclusive(&lock_);return;}
        const bool eligible=active&&owner.player&&owner.data&&owner.hierarchy&&owner.generation;
        active = active && owner.player && owner.data && owner.hierarchy && owner.generation && pose >= 0;
        const Owner custom_owner=active?owner:Owner{};
        const bool changed=custom_owner!=owner_ || (active&&(epoch!=epoch_||pose!=pose_));
        const bool native_changed=native_.status.state!=NativeSeekState::idle&&
            (!eligible||owner!=native_.owner||active);
        if(native_changed)native_.clear();
        // An inactive custom capture was already invalidated on its transition.
        // Do not rewrite its presence array on every ordinary Photo update.
        if (changed)
        {
            present_.fill(false);
            segment_mask_ = 0;
            verified_ = false;
            child_mask_=0;
        }
        owner_ = active ? owner : Owner{};
        epoch_ = epoch;
        pose_ = active ? pose : -1;
        const bool native_active=native_active_locked();
        hierarchy_pointer_.store(active ? owner.hierarchy : native_active?native_.owner.hierarchy:0, std::memory_order_release);
        root_pointer_.store(active ? owner.data + 0x1C0 : native_active?native_.owner.data+0x1C0:0, std::memory_order_release);
        ReleaseSRWLockExclusive(&lock_);
        if(changed||native_changed) stepper_.release();
        if(!active) stepper_.defer_local_time(false);
        if(!publication_allowed||publication_allowed())accessories_.synchronize(eligible,owner);
    }

    void release()
    {
        root_pointer_.store(0, std::memory_order_release);
        hierarchy_pointer_.store(0, std::memory_order_release);
        AcquireSRWLockExclusive(&lock_);
        // An older publisher could have owned this gate when the early fast
        // rejection was written. Its last stores must not survive our release.
        root_pointer_.store(0, std::memory_order_release);
        hierarchy_pointer_.store(0, std::memory_order_release);
        owner_ = {};
        native_.clear();
        pose_ = -1;
        ++epoch_;
        present_.fill(false);
        segment_mask_ = 0;
        verified_ = false;
        child_mask_=0;
        ReleaseSRWLockExclusive(&lock_);
        accessories_.release();
        stepper_.release();
        stepper_.defer_local_time(false);
    }

    // Interactive edits keep the rigid attachment followers live. Native
    // settling is deferred until mouse-up, then gets one fresh bounded budget.
    // Repeated publication of the same edit never restarts that budget.
    void synchronize_edit(std::uint64_t revision, bool dragging, bool (*publication_allowed)())
    {
        if(publication_allowed && !publication_allowed())return;
        // Publish deferral before waiting on either consumer gate. A pending
        // restore ticket can become native-ready before the next posed parent
        // capture; release() alone therefore cannot stop its local reset step.
        if(dragging) stepper_.defer_local_time(true);
        AcquireSRWLockExclusive(&lock_);
        if(publication_allowed && !publication_allowed())
        {
            // Exit may have completed between the early lifetime check and our
            // pre-barrier drag deferral. Undo that stale store before returning.
            // Photo callbacks are serialized, so no newer authorized publisher
            // can own this deferral while the old callback is still unwinding.
            if(dragging)stepper_.defer_local_time(false);
            ReleaseSRWLockExclusive(&lock_);return;
        }
        // The native seek has its own transaction and settling budget. Check
        // under the gate already needed below, without a second lock roundtrip.
        if(!dragging&&revision==0&&native_active_locked())
        {ReleaseSRWLockExclusive(&lock_);return;}
        const bool changed = revision != edit_revision_ || dragging != edit_dragging_;
        if (changed)
        {
            edit_revision_ = revision;
            edit_dragging_ = dragging;
            present_.fill(false);
            segment_mask_ = 0;
            verified_ = false;
        }
        ReleaseSRWLockExclusive(&lock_);
        if (changed) stepper_.release();
        if(!dragging) stepper_.defer_local_time(false);
    }

    static void observe_hierarchy(void *, void *processing)
    {
        if (instance_)
        {
            instance_->capture(reinterpret_cast<std::uintptr_t>(processing));
            instance_->accessories_.observe(reinterpret_cast<std::uintptr_t>(processing));
        }
    }

    // The body adapter brackets only an accepted base-segment consumer. The
    // evaluator marks it applied after native copying succeeds; selection in
    // the menu alone never makes a solved capture eligible for attachments.
    template<class Call> auto invoke_body_consumer(std::uintptr_t data, std::uint32_t epoch, int pose, Call &&call)
    {
        Token token{this,data,epoch,pose,false,false,{}};
        auto *previous=token_;
        token_=&token;
        const auto result=call();
        token_=previous;
        return result;
    }
    void mark_body_applied(const body_pose::JointParams *native_headb=nullptr)
    {
        if(token_ && token_->runtime==this)
        {
            token_->applied=true;
            if(native_headb) { token_->headb=*native_headb; token_->has_headb=true; }
        }
    }

    using Evaluator=void *(*)(void *,void *);
    static void *invoke_hierarchy(void *result,void *processing,Evaluator original)
    {
        if(!instance_ || !instance_->base_)
            return original(result,processing);
        const auto previous=accessory_original_;accessory_original_=original;
        struct Restore{Evaluator previous;~Restore(){accessory_original_=previous;}} restore{previous};
        original=&evaluate_accessory;
        if(!instance_->root_pointer_.load(std::memory_order_acquire))
        {
            if(!instance_->stepper_.needs_release_observation()) return original(result,processing);
            const auto returned=original(result,processing);
            std::uintptr_t context=0,root=0;
            if(read(reinterpret_cast<std::uintptr_t>(processing)+8,context) && read(context+0x10,root) && root>=0x1C0)
                instance_->stepper_.native_hierarchy_completed(root-0x1C0);
            return returned;
        }
        return instance_->follow(result,reinterpret_cast<std::uintptr_t>(processing),original);
    }

    Snapshot snapshot()
    {
        AcquireSRWLockShared(&lock_);
        const Snapshot result{pose_ >= 0, epoch_, segment_mask_, pose_, captured_, rejected_,
                              present_[0] ? world_[0] : SolvedJoint{},
                              present_[44] ? world_[44] : SolvedJoint{}, verified_base_,followers_applied_,followers_rejected_,child_mask_};
        ReleaseSRWLockShared(&lock_);
        return result;
    }

    // UI-only copy of the already observed native solve. Never starts physics
    // or refreshes the actor. The caller owns the sizeable output buffer.
    bool surface_frame(std::uint32_t epoch,int pose,std::uint64_t revision,pose_editor::surface::Frame &out)
    {
        if(!TryAcquireSRWLockShared(&lock_))return false;
        const bool valid=surface_ready_&&epoch_==epoch&&pose_==pose&&pose>=0&&edit_revision_==revision&&
            surface_epoch_==epoch&&surface_pose_==pose&&surface_revision_==revision&&
            GetTickCount64()-surface_time_<=500;
        if(valid)
            out=surface_frame_;
        ReleaseSRWLockShared(&lock_);return valid;
    }

private:
    friend struct PublicationTestAccess;
    friend struct NativeSeekTestAccess;
    struct NativeSeek
    {
        struct BaselineHistory
        {
            Owner owner{};NativeChild child{};body_pose::JointParams headb{};bool valid=false;
        };
        Owner owner{};NativeInventory inventory{};void *client=nullptr;
        NativeSeekStatus status{};std::uint64_t started=0;
        std::array<SolvedJoint,651> world{};std::array<bool,651> present{};
        std::array<float,16> root{};body_pose::JointParams old_head{};
        std::array<std::array<body_pose::JointParams,109>,mapping::rigs.size()> child_baselines{};
        std::array<BaselineHistory,mapping::rigs.size()> baseline_history{};
        // Preflight is transactional even across a partially read new cache.
        // Retained candidates avoid both destructive rollback and job-stack
        // copies. A failed arm leaves the last known pairing intact.
        std::array<std::array<body_pose::JointParams,109>,mapping::rigs.size()> candidate_baselines{};
        std::array<BaselineHistory,mapping::rigs.size()> candidate_history{};
        std::uint32_t capture_phase=0;

        void clear()
        {
            // A whole-struct assignment creates a large temporary with the
            // supported compiler. Invalidating presence and ownership makes
            // the retained matrix storage inaccessible without touching it.
            // Keep read-only follower history: an unchanged native child cache
            // must keep its original paired headb across consecutive seeks.
            owner={};inventory={};client=nullptr;status={};started=0;
            present.fill(false);root.fill(0);old_head={};capture_phase=0;
        }
    };
    struct Token { Runtime *runtime; std::uintptr_t data; std::uint32_t epoch; int pose; bool applied,has_headb; body_pose::JointParams headb; };
    struct Child { std::uintptr_t process=0,data=0,cloth=0; std::uint32_t generation=0; };
    template<class T> static bool read(std::uintptr_t address, T &out)
    {
        SIZE_T copied = 0;
        return address >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(address),
            &out, sizeof(out), &copied) && copied == sizeof(out);
    }

    void capture(std::uintptr_t processing)
    {
        const auto expected_root = root_pointer_.load(std::memory_order_acquire);
        if (!expected_root || !processing) return;
        // processing is a live native argument. This comparison precedes all
        // OS calls and locks and excludes every other actor and cloth rig.
        std::uintptr_t hierarchy = 0;
        std::memcpy(&hierarchy, reinterpret_cast<void *>(processing + 0x28), sizeof(hierarchy));
        if (hierarchy != hierarchy_pointer_.load(std::memory_order_acquire)) return;
        // Processing+8 points back to the native interpreter context. The
        // object-root matrix is context+10; +18/+30 are unrelated workbuffers.
        std::uintptr_t context = 0, root = 0;
        if (!read(processing + 8, context) || !context || !read(context + 0x10, root) || root != expected_root) return;
        // This callback runs inside the body consumer gate. A nonblocking lock
        // also avoids a reentrant engine query waiting on our own cloth work.
        if (!TryAcquireSRWLockExclusive(&lock_)) return;
        std::uintptr_t segment = 0, source = 0;
        std::array<std::uint16_t, 16> record{};
        const auto observation=native_character_refresh::Runtime::current_cohort();
        const bool native_capture=pose_<0&&native_.status.state==NativeSeekState::pending&&!native_.status.decoded&&observation&&
            observation->client==native_.client&&observation->epoch==native_.status.epoch&&observation->serial==native_.status.serial&&
            observation->owner.actor==native_.owner.player&&observation->owner.data==native_.owner.data&&
            observation->owner.generation==native_.owner.generation&&observation->phase>=1&&observation->phase<=3&&
            native_photo::strictly_frozen(base_);
        const auto &capture_owner=native_capture?native_.owner:owner_;
        bool valid = (pose_ >= 0||native_capture) && capture_owner.data + 0x1C0 == root &&
            read(processing + 0x28, hierarchy) && hierarchy == capture_owner.hierarchy &&
            read(processing + 0x38, segment) && read(segment, record) &&
            read(processing + 0x58, source);
        // Static segment ranges for this exact 651-node Chloe hierarchy. These
        // are named joints, not the separate 430 direct parameter indexes.
        constexpr std::array<std::uint16_t, 8> starts{0,205,267,305,377,460,567,626};
        constexpr std::array<std::uint16_t, 8> counts{205,62,38,72,83,107,59,25};
        std::size_t found = starts.size();
        if (valid)
            for (std::size_t i = 0; i < starts.size(); ++i)
                if (record[0] == starts[i] && record[8] == counts[i]) { found = i; break; }
        valid = valid && found != starts.size() && source >= 0x10000;
        std::array<SolvedJoint, 205> values{};
        if (valid)
        {
            const auto bytes = counts[found] * sizeof(SolvedJoint);
            SIZE_T copied = 0;
            // The allocation's first 64-byte record is the identity sentinel.
            valid = ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(source + sizeof(SolvedJoint)),
                values.data(), bytes, &copied) && copied == bytes;
            for (std::size_t i = 0; valid && i < counts[found]; ++i)
                for (float value : values[i].values)
                    valid = valid && std::isfinite(value) && std::abs(value) < 100000.0f;
        }
        if(valid&&native_capture)
        {
            if(found==0)
            {
                native_.present.fill(false);native_.status.parent_segments=0;
                native_.status.captured_children=0;native_.capture_phase=observation->phase;
                valid=read(root,native_.root);
            }
            else valid=native_.capture_phase==observation->phase;
            if(valid)
            {
                for(std::size_t i=0;i<counts[found];++i)
                {native_.world[starts[found]+i]=values[i];native_.present[starts[found]+i]=true;}
                native_.status.parent_segments|=1u<<found;
            }
            ReleaseSRWLockExclusive(&lock_);return;
        }
        if (valid)
        {
            if(found==0)
            {
                verified_=token_ && token_->runtime==this && token_->applied && token_->data==owner_.data &&
                    token_->epoch==epoch_ && token_->pose==pose_;
                // Parent segments are evaluated in separate native consumers.
                // A new base invalidates other segments until recaptured.
                present_.fill(false);
                segment_mask_=0;
                if(verified_ && read(root,object_root_))
                {
                    ++verified_base_;
                    has_native_headb_=token_->has_headb;
                    if(has_native_headb_) native_headb_=token_->headb;
                }
                else verified_=false;
            }
            for (std::size_t i = 0; i < counts[found]; ++i)
            {
                world_[starts[found] + i] = values[i];
                present_[starts[found] + i] = true;
            }
            segment_mask_ |= 1u << found;
            ++captured_;
            // Publish a completed observation here: the UI must not need to
            // race the brief interval between finger/neck output and the next
            // base segment resetting presence. No geometry work runs here.
            if(verified_&&(segment_mask_&0x87u)==0x87u)
            {
                static_assert(sizeof(surface_frame_.solved)==sizeof(world_));
                std::memcpy(surface_frame_.solved.data(),world_.data(),sizeof(world_));
                surface_frame_.present=present_;surface_frame_.object=object_root_;
                surface_epoch_=epoch_;surface_pose_=pose_;surface_revision_=edit_revision_;
                surface_time_=GetTickCount64();surface_ready_=true;
            }
        }
        else ++rejected_;
        ReleaseSRWLockExclusive(&lock_);
    }

    static bool resolve(std::uintptr_t handle,std::uintptr_t &process,std::uint32_t &generation)
    {
        std::uintptr_t indirect=0;
        std::uint32_t current=0;
        return read(handle,indirect) && indirect && read(handle+8,generation) && generation &&
            read(indirect+8,process) && process && read(process+0xBC,current) && current==generation;
    }

    bool child_owner(std::uintptr_t data,std::uintptr_t hierarchy,const mapping::Rig &rig,Child &child,const Owner &parent_owner)
    {
        std::uintptr_t vtable=0,owned_data=0,parent=0,composite=0,composite_owner=0,cloth_owner=0;
        std::uint32_t parent_generation=0,cloth_count=0,id=0;
        std::uint16_t nodes=0,inputs=0;
        return read(hierarchy+4,id) && id==rig.identity && read(hierarchy+0x10,nodes) && nodes==rig.count &&
            read(hierarchy+0x12,inputs) && inputs==rig.count && resolve(data+0x1A8,child.process,child.generation) &&
            read(child.process,vtable) && vtable==base_+0x2BAF780 && read(child.process+0x1A8,owned_data) && owned_data==data &&
            resolve(child.process+0x4E0,parent,parent_generation) && parent==parent_owner.player && parent_generation==parent_owner.generation &&
            read(child.process+0x238,composite) && read(composite+8,composite_owner) && composite_owner==child.process &&
            read(composite+0x140,cloth_count) && cloth_count==1 && read(composite+0x148,child.cloth) && child.cloth &&
            read(child.cloth+0x540,cloth_owner) && cloth_owner==child.process;
    }

    // Caller holds the cloth gate shared or exclusive.
    bool native_active_locked() const
    {return native_.status.state==NativeSeekState::pending||native_.status.state==NativeSeekState::ready;}

    bool capture_native_baselines()
    {
        std::uintptr_t parent_cache=0,confirmed=0;
        if(!read(native_.owner.data+0x100,parent_cache)||
           !read(parent_cache+44*sizeof(body_pose::JointParams),native_.old_head))return false;
        if(!finite_joint_components(native_.old_head))return false;
        for(std::size_t i=0;i<mapping::rigs.size();++i)if(native_.inventory.mask&(1u<<i))
        {
            std::uintptr_t cache=0;
            const auto &child=native_.inventory.children[i];const auto &rig=mapping::rigs[i];const auto count=rig.count;
            auto &baseline=native_.candidate_baselines[i];
            const auto &previous=native_.child_baselines[i];
            const auto &history=native_.baseline_history[i];
            bool same=history.valid&&history.owner==native_.owner&&history.child==child;
            if(!read(child.data+0x100,cache)||!cache)return false;
            for(unsigned j=0;j<count;++j)
            {
                body_pose::JointParams value{};
                if(!read(cache+j*sizeof(value),value))return false;
                if(!finite_joint_components(value))return false;
                if(j<rig.followers&&std::memcmp(&value,&previous[j],sizeof(value)))same=false;
                baseline[j]=value;
            }
            // Re-read without another 109-record stack allocation. Every
            // record and source pointer must remain stable before dispatch.
            for(unsigned j=0;j<count;++j)
            {
                body_pose::JointParams check{};
                if(!read(cache+j*sizeof(check),check)||std::memcmp(&check,&baseline[j],sizeof(check)))return false;
            }
            if(!read(child.data+0x100,confirmed)||confirmed!=cache)return false;
            auto &candidate=native_.candidate_history[i];
            candidate.headb=same?history.headb:native_.old_head;
            candidate.owner=native_.owner;candidate.child=child;candidate.valid=true;
        }
        body_pose::JointParams head{};
        return read(native_.owner.data+0x100,confirmed)&&confirmed==parent_cache&&
            read(parent_cache+44*sizeof(head),head)&&!std::memcmp(&head,&native_.old_head,sizeof(head));
    }
    NativeStepper::Ticket native_ticket(std::size_t rig) const
    {
        const auto &child=native_.inventory.children[rig];
        return {child.process,child.data,child.cloth,native_.owner.player,native_.owner.data,child.generation,
            native_.owner.generation,native_.status.epoch,-1,mapping::rigs[rig].count,
            NativeStepper::Source::native_seek,native_.status.serial};
    }
    bool native_owner_valid()
    {
        std::uintptr_t player=0,data=0,hierarchy=0;std::uint32_t generation=0;
        if(!resolve(native_.owner.data+0x1A8,player,generation)||player!=native_.owner.player||generation!=native_.owner.generation||
           !read(player+0x1A8,data)||data!=native_.owner.data||!read(data+0x20,hierarchy)||hierarchy!=native_.owner.hierarchy)return false;
        for(std::size_t i=0;i<mapping::rigs.size();++i)if(native_.inventory.mask&(1u<<i))
        {
            const auto &expected=native_.inventory.children[i];Child actual{};
            if(!child_owner(expected.data,expected.hierarchy,mapping::rigs[i],actual,native_.owner)||
               actual.process!=expected.process||actual.generation!=expected.generation||actual.cloth!=expected.cloth)return false;
        }
        return true;
    }

    __attribute__((noinline)) void *follow_native(void *result,std::uintptr_t processing,Evaluator original,std::size_t rig_index)
    {
        AcquireSRWLockShared(&lock_);
        const auto epoch=native_.status.epoch,serial=native_.status.serial;
        const auto &rig=mapping::rigs[rig_index];const auto &expected=native_.inventory.children[rig_index];
        std::uintptr_t context=0,root=0,segment=0,source=0,hierarchy=0;
        std::array<std::uint16_t,16> record{};std::array<float,16> child_root{};
        Child child{};
        bool valid=(native_.status.state==NativeSeekState::pending||native_.status.state==NativeSeekState::ready)&&
            native_.status.decoded&&(native_.inventory.mask&(1u<<rig_index))&&native_photo::strictly_frozen(base_)&&
            read(processing+8,context)&&read(context+0x10,root)&&root==expected.data+0x1C0&&
            read(processing+0x28,hierarchy)&&hierarchy==expected.hierarchy&&
            read(processing+0x38,segment)&&read(segment,record)&&record[0]==0&&record[8]==rig.count&&
            child_owner(expected.data,hierarchy,rig,child,native_.owner)&&child.process==expected.process&&
            child.generation==expected.generation&&child.cloth==expected.cloth&&
            read(root,child_root)&&read(processing+0x50,source);
        for(unsigned i=0;valid&&i<16;++i)
            valid=std::isfinite(child_root[i])&&std::abs(child_root[i]-native_.root[i])<0.0001f;
        std::array<body_pose::JointParams,109> inputs{};SIZE_T copied=0;
        valid=valid&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(source),inputs.data(),
            rig.count*sizeof(inputs[0]),&copied)&&copied==rig.count*sizeof(inputs[0]);
        FollowerPlan plan;
        valid=valid&&native_.baseline_history[rig_index].valid&&
            plan.prepare(rig,native_.world,native_.present,inputs.data(),&native_.baseline_history[rig_index].headb,
            native_.child_baselines[rig_index].data());
        if(valid)
        {
            const auto replacement=reinterpret_cast<std::uintptr_t>(plan.joints.data());
            std::memcpy(reinterpret_cast<void *>(processing+0x50),&replacement,sizeof(replacement));
        }
        const auto returned=original(result,reinterpret_cast<void *>(processing));
        bool published=false;
        if(valid)
        {
            std::memcpy(reinterpret_cast<void *>(source+rig.followers*sizeof(body_pose::JointParams)),
                plan.joints.data()+rig.followers,(rig.count-rig.followers)*sizeof(body_pose::JointParams));
            std::memcpy(reinterpret_cast<void *>(processing+0x50),&source,sizeof(source));
            child.data=expected.data;
            published=publish_cloth(rig_index,child,processing,rig.count,true);
        }
        ReleaseSRWLockShared(&lock_);
        if(!valid&&root>=0x1C0)stepper_.native_hierarchy_completed(root-0x1C0);
        if(published)
        {
            AcquireSRWLockExclusive(&lock_);
            if(native_.status.epoch==epoch&&native_.status.serial==serial)
                native_.status.captured_children|=1u<<rig_index;
            ReleaseSRWLockExclusive(&lock_);
        }
        return returned;
    }

    __attribute__((noinline)) void *follow(void *result,std::uintptr_t processing,Evaluator original)
    {
        std::uintptr_t hierarchy=0;
        std::memcpy(&hierarchy,reinterpret_cast<void *>(processing+0x28),sizeof(hierarchy));
        // Hierarchy IDs are read only after a native producer supplied a live
        // hierarchy. The rig identity table excludes foreign rigs before taking the lock.
        if(!hierarchy) return original(result,reinterpret_cast<void *>(processing));
        std::uint32_t identity=0;
        std::memcpy(&identity,reinterpret_cast<void *>(hierarchy+4),sizeof(identity));
        std::size_t rig_index=mapping::rigs.size();
        for(std::size_t i=0;i<mapping::rigs.size();++i)
            if(identity==mapping::rigs[i].identity) { rig_index=i; break; }
        if(rig_index==mapping::rigs.size()) return original(result,reinterpret_cast<void *>(processing));
        AcquireSRWLockShared(&lock_);
        if(native_active_locked())
        {ReleaseSRWLockShared(&lock_);return follow_native(result,processing,original,rig_index);}
        const auto &rig=mapping::rigs[rig_index];
        const auto expected_epoch=epoch_;
        const auto expected_pose=pose_;
        std::uintptr_t context=0,root=0,source=0,segment=0;
        std::array<std::uint16_t,16> record{};
        std::array<float,16> child_root{};
        Child child;
        bool valid=verified_ && pose_>=0 && native_photo::strictly_frozen(base_) &&
            read(processing+8,context) && read(context+0x10,root) && root>=0x1C0 &&
            read(processing+0x38,segment) && read(segment,record) && record[0]==0 && record[8]==rig.count &&
            child_owner(root-0x1C0,hierarchy,rig,child,owner_) && read(root,child_root) && read(processing+0x50,source);
        child.data=root>=0x1C0 ? root-0x1C0 : 0;
        // All three exact child rigs use the same object-space root as Chloe.
        // Different native attachment modes are unsupported, not guessed.
        for(unsigned i=0;valid && i<16;++i)
            valid=std::isfinite(child_root[i]) && std::abs(child_root[i]-object_root_[i])<0.0001f;
        std::array<body_pose::JointParams,109> native{};
        SIZE_T copied=0;
        valid=valid && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(source),native.data(),
            rig.count*sizeof(native[0]),&copied) && copied==rig.count*sizeof(native[0]);
        FollowerPlan plan;
        valid=valid && plan.prepare(rig,world_,present_,native.data(),has_native_headb_ ? &native_headb_ : nullptr);
        if(valid)
        {
            const auto replacement=reinterpret_cast<std::uintptr_t>(plan.joints.data());
            std::memcpy(reinterpret_cast<void *>(processing+0x50),&replacement,sizeof(replacement));
        }
        const auto returned=original(result,reinterpret_cast<void *>(processing));
        if(valid)
        {
            // The native hierarchy evaluator may update its writable named
            // input workspace. Preserve those writes for the untouched sim
            // tail, while retaining the original follower inputs for export.
            std::memcpy(reinterpret_cast<void *>(source+rig.followers*sizeof(body_pose::JointParams)),
                plan.joints.data()+rig.followers,(rig.count-rig.followers)*sizeof(body_pose::JointParams));
            std::memcpy(reinterpret_cast<void *>(processing+0x50),&source,sizeof(source));
            publish_cloth(rig_index,child,processing,rig.count);
        }
        ReleaseSRWLockShared(&lock_);
        if(!valid)
        {
            std::uintptr_t native_context=0,native_root=0;
            if(read(processing+8,native_context) && read(native_context+0x10,native_root) && native_root>=0x1C0)
                stepper_.native_hierarchy_completed(native_root-0x1C0);
        }
        // Counters/registration never upgrade the consumer's shared gate.
        if(TryAcquireSRWLockExclusive(&lock_))
        {
            if(valid)
            {
                ++followers_applied_;
                if(epoch_==expected_epoch && pose_==expected_pose)
                { children_[rig_index]=child; child_mask_|=1u<<rig_index; }
            }
            else ++followers_rejected_;
            ReleaseSRWLockExclusive(&lock_);
        }
        return returned;
    }

    static bool collision_joint(const SolvedJoint &solved,const Affine &object,CollisionJoint &out)
    {
        Affine model;
        body_pose::JointParams joint{};
        if(!solved_affine(solved.values,model) || !affine_joint(multiply(object,model),joint)) return false;
        for(unsigned i=0;i<3;++i) out.position[i]=joint.values[8+i];
        out.position[3]=1;
        for(unsigned i=0;i<4;++i) out.rotation[i]=joint.values[4+i];
        return true;
    }
    bool publish_cloth(std::size_t rig,const Child &child,std::uintptr_t processing,std::uint16_t count,bool native=false)
    {
        if (!native&&edit_dragging_) return false;
        std::uintptr_t solved=0;
        if(!read(processing+0x58,solved) || !solved) return false;
        const auto &world=native?native_.world:world_;
        const auto &present=native?native_.present:present_;
        const auto &root=native?native_.root:object_root_;
        Affine object;
        for(unsigned r=0;r<3;++r) for(unsigned c=0;c<4;++c) object.values[r*4+c]=root[c*4+r];
        const NativeStepper::Ticket ticket=native?native_ticket(rig):NativeStepper::Ticket{child.process,child.data,child.cloth,owner_.player,owner_.data,
            child.generation,owner_.generation,epoch_,pose_,count};
        return stepper_.publish(rig,ticket,[&](NativeStepper::Anchors &anchors)
        {
            for(std::size_t i=0;i<world.size();++i)
                anchors.parent_present[i]=present[i] && collision_joint(world[i],object,anchors.parent[i]);
            // The native evaluator just wrote this exact named-count allocation.
            // Copy one record at a time to avoid adding a large job-stack array.
            for(std::size_t i=0;i<count;++i)
            {
                SolvedJoint record;
                std::memcpy(&record,reinterpret_cast<void *>(solved+(i+1)*sizeof(record)),sizeof(record));
                anchors.child_present[i]=collision_joint(record,object,anchors.child[i]);
                if(!anchors.child_present[i]) return false;
            }
            return anchors.parent_present[0] && anchors.parent_present[44];
        });
    }

    inline static Runtime *instance_ = nullptr;
    inline static thread_local Evaluator accessory_original_=nullptr;
    static void *evaluate_accessory(void *result,void *processing)
    {return instance_->accessories_.hierarchy(result,processing,accessory_original_);}
    inline static thread_local Token *token_=nullptr;
    SRWLOCK lock_ = SRWLOCK_INIT;
    std::atomic<std::uintptr_t> root_pointer_{0};
    std::atomic<std::uintptr_t> hierarchy_pointer_{0};
    Owner owner_{};
    std::uintptr_t base_=0;
    std::array<Child,mapping::rigs.size()> children_{};
    std::array<float,16> object_root_{};
    pose_editor::surface::Frame surface_frame_{};
    bool surface_ready_=false;std::uint32_t surface_epoch_=0;int surface_pose_=-1;
    std::uint64_t surface_revision_=0,surface_time_=0;
    std::array<SolvedJoint, 651> world_{};
    std::array<bool, 651> present_{};
    std::uint32_t epoch_ = 0, segment_mask_ = 0;
    int pose_ = -1;
    std::uint64_t captured_ = 0, rejected_ = 0;
    std::uint64_t verified_base_=0,followers_applied_=0,followers_rejected_=0;
    std::uint32_t child_mask_=0;
    bool verified_=false;
    std::uint64_t edit_revision_=0;
    bool edit_dragging_=false;
    body_pose::JointParams native_headb_{};
    bool has_native_headb_=false;
    NativeStepper stepper_{};
    accessory::Runtime accessories_{};
    NativeSeek native_{};
};
}
