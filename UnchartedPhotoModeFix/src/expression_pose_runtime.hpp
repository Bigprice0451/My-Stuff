#pragma once
#include "diagnostic_history.hpp"
#include <sstream>
#include <iomanip>
#include <locale>

#include "expression_pose_data.hpp"
#include "eye_gaze.hpp"
#include "native_photo_freeze.hpp"
#include "native_face_capture.hpp"
#include "native_face_material_capture.hpp"
#include "native_face_material_replay.hpp"
#include "native_face_recipe.hpp"
#include "native_deferred_face.hpp"
#include "tongue_controls.hpp"
#include <bcrypt.h>
#include <atomic>
#include <limits>
#include <utility>

namespace expression_pose
{
enum class OwnerFailureCode : std::uint8_t { none, read, mismatch, zero_identity, unavailable };
struct OwnerFailure
{
    OwnerFailureCode code=OwnerFailureCode::none;
    std::uint8_t width=0;
    std::uintptr_t address=0;
    std::uint64_t actual=0,expected=0;
};
// Face-only middleware for the already installed native hierarchy hook. It
// owns one scoped deferred-job identity hook and no native animation layer. Consumer order is gaze ->
// expression -> body -> attachment. Synchronization never holds a later gate
// while acquiring an earlier one; release waits for complete native consumers.
class Runtime
{
public:
    using Evaluator = eye_gaze::Runtime::Evaluator;
    using Invoker = eye_gaze::Runtime::HierarchyInvoker;
    using OwnerIdentity = eye_gaze::OwnerIdentity;
    using OwnerValidator = bool (*)(const OwnerIdentity &expected);
    using DetailedOwnerValidator = bool (*)(const OwnerIdentity &expected,OwnerFailure &failure);
    enum class Invalidation : std::uint8_t { none, clocks_not_frozen, owner_not_proven };
    struct Snapshot
    {
        bool installed = false, frozen = false;
        int selected = -1;
        std::uint32_t epoch = 0, observed_segments = 0, applied_segments = 0;
        std::uint64_t consumers = 0, applied = 0, rejected = 0;
        std::uint64_t native_saved_id = 0;
        native_face::ReplayState replay_state = native_face::ReplayState::idle;
        // Retained until an explicit successful selection/reset, so a later
        // valid Photo update cannot hide why a worker discarded the face.
        Invalidation invalidation = Invalidation::none;
        std::uint32_t invalidation_segment = 0, invalidation_epoch = 0;
        native_photo::FreezeFailure freeze_failure{};
        OwnerIdentity invalidated_owner{};
        OwnerFailure owner_failure{};
        bool material_hook=false;
        std::uint64_t material_copies=0,material_rejected=0;
    };
    Runtime() = default;
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    // Arrays and the downstream adapter are immutable for the pinned DLL's
    // lifetime. Activate only after the host proves its shared hook is ready.
    bool configure(std::uintptr_t base, std::size_t image_size, const body_pose::PoseView *poses,
                   std::size_t count, OwnerValidator owner_current, Invoker downstream = nullptr,
                   DetailedOwnerValidator detailed_owner = nullptr)
    {
        if (configured_) return base == base_ && poses == poses_ && count == count_ &&
            owner_current == owner_current_ && downstream == downstream_ && detailed_owner==detailed_owner_;
        if (!base || image_size < 0x3FE1090 || base > std::numeric_limits<std::uintptr_t>::max()-image_size ||
            !owner_current || !valid_library(poses, count)) return false;
        base_ = base;
        poses_ = poses;
        count_ = count;
        downstream_ = downstream;
        owner_current_ = owner_current;
        detailed_owner_ = detailed_owner;
        configured_ = true;
        return true;
    }
    bool activate()
    {
        if (!configured_) return false;
        installed_.store(true, std::memory_order_release);
        return true;
    }

    // Install after the shared hierarchy/interpreter hooks are ready, before
    // exposing custom faces. A failure leaves this feature disabled by the host.
    // This hook only scopes immutable native job identity; it never changes LOD.
    bool install_deferred_hook()
    {
        if(deferred_attempted_)return deferred_installed_;
        deferred_attempted_=true;
        if(!configured_||deferred_instance_)return false;
        constexpr std::array<std::uint8_t,31> entry{
            0x48,0x8B,0xC4,0x48,0x89,0x58,0x10,0x48,0x89,0x70,0x18,0x48,0x89,0x78,0x20,0x55,
            0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xEC,0x00,0x02,0x00,0x00};
        constexpr std::array<std::uint8_t,22> context{
            0x44,0x89,0x5D,0x50,0x45,0x33,0xE4,0x89,0x7D,0x08,0x89,0x45,0x00,
            0xC5,0xF9,0xEF,0xC0,0xC5,0xFA,0x7F,0x45,0x38};
        constexpr std::array<std::uint8_t,15> record{
            0x49,0x89,0x29,0x49,0x89,0x79,0x08,0x49,0x89,0x71,0x10,0x49,0x89,0x49,0x18};
        constexpr std::array<std::uint8_t,13> hierarchy{
            0x48,0x8D,0x55,0x80,0x48,0x8D,0x4D,0x58,0xE8,0xB8,0x0C,0x6C,0x00};
        std::array<std::uint8_t,31> a{};std::array<std::uint8_t,22> b{};
        std::array<std::uint8_t,15> c{};std::array<std::uint8_t,13> d{};
        if(!native_photo::read(base_+native_face::deferred::job_rva,a)||a!=entry||
           !native_photo::read(base_+0x1A937D6,b)||b!=context||
           !native_photo::read(base_+0x177FF38,c)||c!=record||
           !native_photo::read(base_+0x1ABA96B,d)||d!=hierarchy)return false;
        auto *target=reinterpret_cast<void *>(base_+native_face::deferred::job_rva);
        if(MH_CreateHook(target,reinterpret_cast<void *>(&deferred_hook),reinterpret_cast<void **>(&deferred_original_))!=MH_OK)return false;
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(&deferred_hook),&pinned))
        {MH_RemoveHook(target);return false;}
        deferred_instance_=this;
        if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);deferred_instance_=nullptr;return false;}
        deferred_installed_=true;return true;
    }

    // The render publisher copies scalars synchronously into its own frame
    // storage. A private source belongs only to this invocation; it never
    // replaces FgData's shared animation cache or escapes into a queued draw.
    bool install_material_hook()
    {
        if(material_attempted_)return material_installed_;
        material_attempted_=true;
        if(!configured_||material_instance_||!native_face::render_copy::verified_code(base_))return false;
        auto *target=reinterpret_cast<void *>(base_+native_face::render_copy::guard::scalar_copy_rva);
        if(MH_CreateHook(target,reinterpret_cast<void *>(&material_hook),reinterpret_cast<void **>(&material_original_))!=MH_OK)return false;
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(&material_hook),&pinned))
        {MH_RemoveHook(target);return false;}
        material_instance_=this;
        if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);material_instance_=nullptr;return false;}
        material_installed_=true;return true;
    }

    template<class Publisher>
    void invoke_material_copy(void *instance,bool update,const void *cache,Publisher &&publish)
    {
        const auto incoming=reinterpret_cast<std::uintptr_t>(cache);
        const auto root=expected_root_.load(std::memory_order_acquire);
        if(!installed_.load(std::memory_order_acquire)||!frozen_.load(std::memory_order_acquire)||
           !native_saved_id_.load(std::memory_order_acquire)||root<0x101C0||incoming!=root-0x190)
        {std::forward<Publisher>(publish)(instance,update,cache);return;}
        SharedGuard guard(gate_);
        // Match the embedded cache AND the current native generation. A reused
        // address, foreign character, thaw or reset always takes the native path.
        const bool selected=native_saved_id_.load(std::memory_order_acquire)!=0;
        const bool current=installed_.load()&&frozen_.load()&&selected&&
            incoming==owner_.data+0x30&&native_photo::strictly_frozen(base_)&&owner_current_(owner_);
        native_face::render_copy::PrivateSource source;
        const bool ready=current&&source.prepare(incoming,owner_.data,owner_.skeleton,owner_.hierarchy,native_materials_)&&
            owner_current_(owner_)&&native_photo::strictly_frozen(base_);
        if(!ready)
        {
            material_rejected_.fetch_add(1,std::memory_order_relaxed);
            if(selected)replay_state_.store(native_face::ReplayState::geometry_only,std::memory_order_release);
            std::forward<Publisher>(publish)(instance,update,cache);return;
        }
        // Both complete original callees are byte-guarded at installation.
        // Their native allocations and wrinkle locks remain authoritative.
        std::forward<Publisher>(publish)(instance,update,source.cache.data());
        material_copies_.fetch_add(1,std::memory_order_relaxed);
        if(replay_state_.exchange(native_face::ReplayState::geometry_and_materials,std::memory_order_acq_rel)!=
           native_face::ReplayState::geometry_and_materials)
            diagnostic_history::record("expression_material_source_copied",[&]{return history_fields()+
                ",\"boundary\":\"native_render_scalar_copy\",\"owned_control_count\":24";});
    }

    template<class Consumer> void invoke_deferred_job(void *job,Consumer &&consume)
    {
        native_face::deferred::Job observed;
        const auto root=expected_root_.load(std::memory_order_acquire);
        const bool relevant=installed_.load(std::memory_order_acquire)&&frozen_.load(std::memory_order_acquire)&&
            needs_consumer()&&root>=0x10000+0x1C0&&
            observed.capture(reinterpret_cast<std::uintptr_t>(job),root-0x1C0);
        const auto *previous=deferred_job_;
        deferred_job_=relevant ? &observed : nullptr;
        struct Restore {const native_face::deferred::Job *previous;~Restore(){deferred_job_=previous;}} restore{previous};
        // No expression gate here: native jobs may wait for their own locks.
        // Each exact interpreter below acquires the normal release barrier.
        std::forward<Consumer>(consume)();
    }

    bool request(std::size_t index, std::uint32_t observed_epoch)
    {
        if (index >= count_ || !accepts(observed_epoch)) return false;
        pending_.store((std::uint64_t{observed_epoch} << 32) | (index + 1), std::memory_order_release);
        return observed_epoch == epoch_.load(std::memory_order_acquire);
    }
    struct TongueSnapshot {tongue::Controls controls{};bool editing=false;};
    TongueSnapshot tongue_snapshot() const
    {SharedGuard guard(gate_);return {tongue_current()?tongue_controls_:tongue::Controls{},tongue_edit_active()};}
    bool edit_tongue(const tongue::Controls &controls,std::uint32_t observed_epoch,bool editing)
    {
        tongue::Prepared prepared;
        if(!accepts(observed_epoch)||!tongue::prepare(controls.angles,prepared,controls.extension_mm))return false;
        AcquireSRWLockExclusive(&gate_);
        const bool accepted=accepts(observed_epoch)&&!face_capture_.active();
        if(accepted)
        {
            if(!(tongue_controls_==controls))++history_tongue_revision_;
            tongue_controls_=controls;tongue_prepared_=prepared;
            tongue_epoch_.store(observed_epoch,std::memory_order_release);
            tongue_changed_.store(prepared.changed,std::memory_order_release);
            // Capture waits for an edit to finish. This lease changes no jaw or
            // facial controls; the source expression stays intact throughout.
            tongue_edit_until_.store(editing?GetTickCount64()+250:0,std::memory_order_release);
            if(!editing)diagnostic_history::record("tongue_edit_committed",[&]{return history_fields()+","+history_tongue_fields();});
        }
        ReleaseSRWLockExclusive(&gate_);return accepted;
    }
    void end_tongue_edit(){tongue_edit_until_.store(0,std::memory_order_release);}
    // UI submits an owned copy. Rig hashing and selection happen only during
    // Photo synchronization; no caller-owned recipe pointer survives this call.
    // Material status stays geometry_only until the native render publisher
    // has actually consumed this selection's private 24-control source.
    bool request_native_face(const native_face::Recipe &recipe,std::uint64_t saved_id,
                             std::uint32_t observed_epoch,native_face::ReplayValidation *validation=nullptr,
                             std::string_view saved_name={})
    {
        const auto checked=native_face::validate_replay(recipe);
        if(validation)*validation=checked;
        if(!saved_id||!checked||!accepts(observed_epoch))return false;
        AcquireSRWLockExclusive(&gate_);
        const bool accepted=accepts(observed_epoch);
        if(accepted)
        {
            pending_native_=recipe;pending_native_id_=saved_id;pending_native_name_=saved_name;
            replay_state_.store(native_face::ReplayState::queued,std::memory_order_release);
            pending_.store((std::uint64_t{observed_epoch}<<32)|native_intent,std::memory_order_release);
        }
        ReleaseSRWLockExclusive(&gate_);
        return accepted;
    }
    void request_reset()
    {
        const auto epoch = epoch_.load(std::memory_order_acquire);
        if (accepts(epoch)) pending_.store((std::uint64_t{epoch} << 32) | reset_intent, std::memory_order_release);
    }
    bool request_face_capture(std::uint32_t observed_epoch)
    { return accepts(observed_epoch) && !tongue_edit_active() && face_capture_.request(observed_epoch); }
    native_face::Status face_capture_status() const { return face_capture_.status(); }
    std::optional<native_face::Snapshot> face_capture_snapshot() const { return face_capture_.snapshot(); }

    // Check the host's callback lifetime after the consumer barrier. A revoked
    // callback must neither consume fresh UI intent nor republish face ownership.
    void synchronize(bool frozen, const OwnerIdentity &current, bool (*publication_allowed)())
    {
        if (!installed_.load(std::memory_order_acquire)) return;
        const bool eligible = frozen && current.data >= 0x10000 && current.skeleton >= 0x10000 &&
            current.hierarchy >= 0x10000 && current.player_generation &&
            current.data <= std::numeric_limits<std::uintptr_t>::max()-0x200;
        AcquireSRWLockExclusive(&gate_);
        if (publication_allowed && !publication_allowed())
        { ReleaseSRWLockExclusive(&gate_); return; }
        const auto pending = pending_.exchange(0, std::memory_order_acq_rel);
        const bool changed = owner_ != current;
        if (!eligible || changed)
        {
            if (frozen_.load() || needs_consumer() || changed) advance_epoch();
            clear_selection();
        }
        owner_ = eligible ? current : OwnerIdentity{};
        expected_skeleton_.store(owner_.skeleton, std::memory_order_release);
        expected_root_.store(owner_.data ? owner_.data+0x1C0 : 0, std::memory_order_release);
        frozen_.store(eligible, std::memory_order_release);
        if (eligible && !changed && static_cast<std::uint32_t>(pending >> 32) == epoch_.load(std::memory_order_acquire))
        {
            const auto intent = static_cast<std::uint32_t>(pending);
            if (intent == reset_intent)
            {
                advance_epoch();
                clear_selection(true);
            }
            else if (intent > 0 && intent <= count_)
            {
                clear_selection(true);
                selected_.store(static_cast<int>(intent-1), std::memory_order_release);
                diagnostic_history::record("expression_selection_accepted",[&]{return history_fields();});
            }
            else if(intent==native_intent)
            {
                native_face::Fingerprint fingerprint;
                native_face::PreparedGeometry prepared;
                const auto result=capture_fingerprint(owner_.hierarchy,fingerprint) ?
                    native_face::prepare_geometry(pending_native_,fingerprint,prepared) :
                    native_face::PrepareResult::different_hierarchy;
                if(result==native_face::PrepareResult::ready)
                {
                    clear_selection(true);
                    native_geometry_=prepared;
                    native_materials_=pending_native_.material_controls;
                    native_descriptor_={layout::allowed_face_mask,native_geometry_.joints.data(),
                        native_controls_.data(),layout::hierarchy_id,0};
                    native_saved_id_.store(pending_native_id_,std::memory_order_release);
                    history_native_name_=std::move(pending_native_name_);
                    replay_state_.store(native_face::ReplayState::geometry_only,std::memory_order_release);
                    diagnostic_history::record("expression_selection_accepted",[&]{return history_fields();});
                }
                else replay_state_.store(result==native_face::PrepareResult::invalid_recipe ?
                    native_face::ReplayState::invalid_recipe : native_face::ReplayState::different_hierarchy,
                    std::memory_order_release);
            }
        }
        face_capture_.update(eligible,epoch_.load(std::memory_order_acquire),selected_.load(std::memory_order_acquire),
                             native_saved_id_.load(std::memory_order_acquire));
        ReleaseSRWLockExclusive(&gate_);
    }

    // Called before Space/Photo exit releases any native pause contribution.
    // Direct native inputs were never written, so reset needs no stale replay.
    void release()
    {
        AcquireSRWLockExclusive(&gate_);
        advance_epoch();
        pending_.store(0, std::memory_order_release);
        frozen_.store(false, std::memory_order_release);
        owner_ = {};
        expected_skeleton_.store(0, std::memory_order_release);
        expected_root_.store(0, std::memory_order_release);
        clear_selection();
        face_capture_.invalidate();
        ReleaseSRWLockExclusive(&gate_);
    }

    template<class Consumer>
    std::uint32_t invoke_consumer(const void *context, std::uint32_t segment, Consumer &&consume,
                                 const std::uint32_t *commands=nullptr,std::uint32_t words=0)
    {
        if (!context || !facial_segment(segment) ||
            !needs_consumer())
            return std::forward<Consumer>(consume)();
        std::uintptr_t skeleton = 0, root = 0;
        std::memcpy(&skeleton, context, sizeof(skeleton));
        std::memcpy(&root, static_cast<const std::uint8_t *>(context)+0x10, sizeof(root));
        const auto expected_root=expected_root_.load(std::memory_order_acquire);
        if (skeleton != expected_skeleton_.load(std::memory_order_acquire) || !expected_root ||
            (root!=expected_root && (root || !deferred_job_)))return std::forward<Consumer>(consume)();
        // Nested native work inherits the existing gate. The hierarchy adapter
        // still compares context and segment, excluding any unrelated work.
        if (active_scope_) return std::forward<Consumer>(consume)();
        SharedGuard guard(gate_);
        const int selected = selected_.load(std::memory_order_acquire);
        if (!needs_consumer() || !frozen_.load(std::memory_order_acquire) ||
            owner_.skeleton != skeleton || owner_.data+0x1C0 != expected_root) return std::forward<Consumer>(consume)();
        native_face::deferred::Output output{};
        const bool deferred=root==0;
        if(deferred)
        {
            output=deferred_job_->match(context,commands,words,segment,owner_.data,owner_.skeleton);
            if(!output.cache)return std::forward<Consumer>(consume)();
        }
        else if(face_capture_.active())
        {
            output=native_face::deferred::read_output(commands,words,segment);
            if(output.lock!=owner_.data+0x220)output={};
        }
        // Use the body's authoritative guarded resolver again on this worker.
        // An actor may be replaced between two Photo updates while pointers
        // remain equal; the live generation must still match this selection.
        native_photo::FreezeFailure freeze_failure;
        OwnerFailure owner_failure;
        const bool clocks_frozen=native_photo::strictly_frozen(base_,&freeze_failure);
        const bool owner_proven=clocks_frozen && (detailed_owner_ ? detailed_owner_(owner_,owner_failure) : owner_current_(owner_));
        if (!clocks_frozen || !owner_proven)
        {
            // This separate lock is used only for rare failure publication,
            // explicit clearing and copied UI snapshots. Its order is always
            // expression gate -> failure gate; snapshots take only the latter.
            const auto reason=clocks_frozen ? Invalidation::owner_not_proven : Invalidation::clocks_not_frozen;
            const auto event=(std::uint64_t{epoch_.load(std::memory_order_acquire)}<<32)|
                (std::uint64_t{segment}<<8)|static_cast<std::uint8_t>(reason);
            AcquireSRWLockExclusive(&failure_gate_);
            if(!invalidation_.load(std::memory_order_acquire))
            {
                freeze_failure_=freeze_failure;invalidated_owner_=owner_;owner_failure_=owner_failure;
                invalidation_.store(event,std::memory_order_release);
            }
            ReleaseSRWLockExclusive(&failure_gate_);
            selected_.store(-1, std::memory_order_release);
            native_saved_id_.store(0,std::memory_order_release);
            replay_state_.store(native_face::ReplayState::unavailable,std::memory_order_release);
            frozen_.store(false, std::memory_order_release);
            advance_epoch();
            face_capture_.invalidate();
            return std::forward<Consumer>(consume)();
        }
        Scope scope{this, owner_, reinterpret_cast<std::uintptr_t>(context), segment,
            selected>=0 ? poses_[selected].descriptor :
                (native_saved_id_.load(std::memory_order_acquire) ? &native_descriptor_ : nullptr),
            epoch_.load(std::memory_order_acquire),deferred,output.cache};
        Scope *previous = active_scope_;
        active_scope_ = &scope;
        struct RestoreScope { Scope *previous; ~RestoreScope() { active_scope_ = previous; } } restore{previous};
        observed_segments_.fetch_or(1u << segment, std::memory_order_relaxed);
        consumers_.fetch_add(1, std::memory_order_relaxed);
        return std::forward<Consumer>(consume)();
    }

    void *invoke_hierarchy(void *result, void *processing, Evaluator original)
    {
        auto *scope = active_scope_;
        if (!scope || scope->runtime != this) return invoke_next(result, processing, original);
        return evaluate_scoped(result, processing, original, *scope);
    }
    Snapshot snapshot() const
    {
        SharedGuard guard(failure_gate_);
        const auto invalidation=invalidation_.load(std::memory_order_acquire);
        return {installed_.load(), frozen_.load(), selected_.load(), epoch_.load(), observed_segments_.load(),
                applied_segments_.load(), consumers_.load(), applied_.load(), rejected_.load(),
                native_saved_id_.load(),replay_state_.load(),static_cast<Invalidation>(invalidation&0xFF),
                static_cast<std::uint32_t>((invalidation>>8)&0xFF),static_cast<std::uint32_t>(invalidation>>32),
                freeze_failure_,invalidated_owner_,owner_failure_,material_installed_,material_copies_.load(),material_rejected_.load()};
    }

private:
    friend struct PublicationTestAccess;
    struct SharedGuard
    {
        SRWLOCK &lock;
        explicit SharedGuard(SRWLOCK &value) : lock(value) { AcquireSRWLockShared(&lock); }
        ~SharedGuard() { ReleaseSRWLockShared(&lock); }
    };
    struct Scope
    {
        Runtime *runtime;
        OwnerIdentity owner;
        std::uintptr_t context;
        std::uint32_t segment;
        const body_pose::PoseDescriptor *pose;
        std::uint32_t epoch;
        bool deferred=false;
        std::uintptr_t frame_key=0;
    };
    using DeferredJob=void (*)(void *);
    using MaterialPublisher=void (*)(void *,bool,const void *);
    static void material_hook(void *instance,bool update,const void *cache)
    {
        auto &runtime=*material_instance_;
        runtime.invoke_material_copy(instance,update,cache,runtime.material_original_);
    }
    static void deferred_hook(void *job)
    {
        auto &runtime=*deferred_instance_;
        runtime.invoke_deferred_job(job,[&]{runtime.deferred_original_(job);});
    }
    bool accepts(std::uint32_t epoch) const
    {
        return installed_.load(std::memory_order_acquire) && frozen_.load(std::memory_order_acquire) &&
            epoch != std::numeric_limits<std::uint32_t>::max() && epoch == epoch_.load(std::memory_order_acquire);
    }
    bool has_selection() const
    {return selected_.load(std::memory_order_acquire)>=0||native_saved_id_.load(std::memory_order_acquire)!=0;}
    bool tongue_edit_active() const
    {return tongue_current()&&tongue_edit_until_.load(std::memory_order_acquire)>GetTickCount64();}
    bool tongue_current() const
    {return tongue_epoch_.load(std::memory_order_acquire)==epoch_.load(std::memory_order_acquire);}
    bool needs_consumer() const
    {return has_selection()||face_capture_.active()||(tongue_current()&&tongue_changed_.load(std::memory_order_acquire))||tongue_edit_active();}
    void advance_epoch()
    {
        auto value = epoch_.load(std::memory_order_acquire);
        while (value != std::numeric_limits<std::uint32_t>::max() &&
               !epoch_.compare_exchange_weak(value, value+1, std::memory_order_acq_rel)) {}
    }
    void clear_selection(bool clear_invalidation=false)
    {
        if(has_selection())diagnostic_history::record("expression_released",[&]{return history_fields()+
            ",\"reason\":"+diagnostic_history::quote(clear_invalidation?"selection_or_reset":"playback_or_owner_change");});
        ++history_selection_;history_native_name_.clear();history_tongue_revision_=0;
        tongue_controls_={};tongue_prepared_={};tongue_changed_.store(false,std::memory_order_release);
        tongue_epoch_.store(0,std::memory_order_release);
        end_tongue_edit();
        selected_.store(-1, std::memory_order_release);
        native_saved_id_.store(0,std::memory_order_release);
        replay_state_.store(native_face::ReplayState::idle,std::memory_order_release);
        observed_segments_.store(0, std::memory_order_relaxed);
        applied_segments_.store(0, std::memory_order_relaxed);
        if(clear_invalidation)
        {
            AcquireSRWLockExclusive(&failure_gate_);
            freeze_failure_={};invalidated_owner_={};owner_failure_={};
            invalidation_.store(0,std::memory_order_release);
            ReleaseSRWLockExclusive(&failure_gate_);
        }
    }
    void *invoke_next(void *result, void *processing, Evaluator original)
    {
        return downstream_ ? downstream_(result, processing, original) : original(result, processing);
    }
    // A requested base observation hashes the actual native430 bind records.
    // The captured key later prevents replay onto a merely similarly named rig.
    // CNG hashes bytes only; it does not call any native game function.
    static __declspec(noinline) bool capture_fingerprint(std::uintptr_t hierarchy,native_face::Fingerprint &out)
    {
        std::array<std::uint8_t,64> header{},after{};
        if(!native_photo::read(hierarchy,header))return false;
        std::uint32_t id=0,offset=0;std::uint16_t named=0,direct=0;
        std::memcpy(&id,header.data()+4,4);std::memcpy(&offset,header.data()+0x20,4);
        std::memcpy(&named,header.data()+0x10,2);std::memcpy(&direct,header.data()+0x12,2);
        if(id!=expression_pose::layout::hierarchy_id||named!=651||direct!=430||offset<64||offset>65536)return false;
        std::array<body_pose::JointParams,430> binds{};
        if(!native_photo::read(hierarchy+offset,binds)||!native_photo::read(hierarchy,after)||header!=after)return false;
        BCRYPT_ALG_HANDLE algorithm=nullptr;
        BCRYPT_HASH_HANDLE hash=nullptr;
        bool okay=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
        native_face::Fingerprint fingerprint;
        if(okay)okay=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
        if(okay)okay=BCryptHashData(hash,reinterpret_cast<PUCHAR>(binds.data()),static_cast<ULONG>(sizeof(binds)),0)>=0;
        if(okay)okay=BCryptFinishHash(hash,fingerprint.bind_sha256.data(),32,0)>=0;
        if(hash)BCryptDestroyHash(hash);
        if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
        if(okay)out=fingerprint;
        return okay;
    }
    static __declspec(noinline) bool capture_solved(std::uintptr_t processing,native_face::Observation &observation)
    {
        std::uintptr_t source=0;
        const auto &group=layout::segments[observation.segment];
        alignas(16) std::array<native_face::Solved,205> solved{};
        if(!native_photo::read(processing+0x58,source)||source<0x10000||source>std::numeric_limits<std::uintptr_t>::max()-64)return false;
        SIZE_T copied=0;
        const auto size=group.named_count*sizeof(native_face::Solved);
        // Native output begins with one64-byte identity sentinel.
        if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(source+64),solved.data(),size,&copied)||copied!=size)return false;
        std::size_t index=0;
        for(const auto &slot:native_face::slots())if(slot.segment==observation.segment)
            observation.solved[index++]=solved[slot.local];
        if(observation.segment==0)observation.head=solved[44];
        return true;
    }
    __declspec(noinline) void *evaluate_scoped(void *result, void *processing, Evaluator original, const Scope &scope)
    {
        const auto address = reinterpret_cast<std::uintptr_t>(processing);
        const auto &group = layout::segments[scope.segment];
        std::uintptr_t hierarchy = 0, segment = 0, context = 0, root = 0, input = 0;
        std::uint32_t segment_offset = 0;
        std::array<std::uint16_t, 16> record{};
        // Eye segment0 expands89 direct inputs into205 named nodes. Facial
        // segment5 expands88 into107. Always size for the full named workspace.
        alignas(16) std::array<body_pose::JointParams, 205> scratch{};
        std::optional<native_face::Observation> observation;
        bool observing=face_capture_.active();
        bool valid = native_photo::read(address+8, context) && context == scope.context &&
            native_photo::read(context+0x10, root) && root == (scope.deferred ? 0 : scope.owner.data+0x1C0) &&
            native_photo::read(address+0x28, hierarchy) && hierarchy == scope.owner.hierarchy &&
            native_photo::read(hierarchy+0x2C, segment_offset) && segment_offset >= 64 && segment_offset <= 65536 &&
            native_photo::read(address+0x38, segment) && segment == hierarchy+segment_offset+scope.segment*32 &&
            native_photo::read(segment, record) && record[0] == group.named_start &&
            record[8] == group.named_count && record[9] == group.direct_count &&
            native_photo::read(address+0x50, input) && input >= 0x10000 && !(input & 15);
        SIZE_T copied = 0;
        const std::size_t bytes = group.named_count * sizeof(body_pose::JointParams);
        valid = valid && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(input),
            scratch.data(), bytes, &copied) && copied == bytes;
        if (!valid)
        {
            if(observing)face_capture_.reject(scope.epoch,native_face::CaptureFailure::input_read,static_cast<std::uint16_t>(scope.segment));
            rejected_.fetch_add(1, std::memory_order_relaxed);
            return invoke_next(result, processing, original);
        }
        if(observing)
        {
            observation.emplace();
            observation->frame_key=scope.frame_key;
            observation->segment=static_cast<std::uint16_t>(scope.segment);
            for(const auto &slot:native_face::slots())if(slot.segment==scope.segment)
                observation->native[observation->count++]=scratch[slot.local];
            if(scope.segment==0)
            {
                std::array<float,27> values{};
                observing=capture_fingerprint(hierarchy,observation->fingerprint);
                if(!observing)face_capture_.reject(scope.epoch,native_face::CaptureFailure::rig_fingerprint,0);
                else if(!native_face::capture_material_controls(address,segment,record,values))
                {observing=false;face_capture_.reject(scope.epoch,native_face::CaptureFailure::material_read,0);}
                if(observing)for(std::size_t i=0;i<native_face::control_inputs.size();++i)
                    observation->controls[i]=values[native_face::control_inputs[i]];
            }
        }
        bool applied=scope.pose && apply_inputs({scratch.data(), group.named_count}, scope.segment, *scope.pose);
        if(tongue_current())applied=tongue::apply({scratch.data(),group.named_count},scope.segment,tongue_prepared_)||applied;
        if(observing)
        {
            std::size_t index=0;
            for(const auto &slot:native_face::slots())if(slot.segment==scope.segment)
                observation->expression[index++]=scratch[slot.local];
        }
        auto **field = reinterpret_cast<body_pose::JointParams **>(address+0x50);
        auto *native_input = *field;
        if(applied)*field = scratch.data();
        struct RestoreInput
        {
            body_pose::JointParams **field;
            body_pose::JointParams *original;
            ~RestoreInput() { *field = original; }
        } restore{field, native_input};
        void *returned = invoke_next(result, processing, original);
        if(observing)
        {
            if(capture_solved(address,*observation))face_capture_.observe(*observation,scope.epoch);
            else face_capture_.reject(scope.epoch,native_face::CaptureFailure::solved,static_cast<std::uint16_t>(scope.segment));
        }
        // Preserve native generated helpers for later exports, but leave the
        // direct animation inputs/cache byte-exact for reset and playback.
        if(applied)
        {
            std::memcpy(native_input+group.direct_count, scratch.data()+group.direct_count,
                        (group.named_count-group.direct_count)*sizeof(body_pose::JointParams));
            applied_.fetch_add(1, std::memory_order_relaxed);
            applied_segments_.fetch_or(1u << scope.segment, std::memory_order_relaxed);
            history_applied(scope.segment);
        }
        return returned;
    }

    std::string history_fields()const
    {
        const int selected=selected_.load();
        const auto name=selected>=0?std::string_view(poses_[selected].label):
            native_saved_id_.load()?std::string_view(history_native_name_):std::string_view("Game expression");
        return "\"epoch\":"+std::to_string(epoch_.load())+",\"selection_id\":"+std::to_string(history_selection_)+
            ",\"index\":"+std::to_string(selected)+",\"name\":"+diagnostic_history::quote(name)+
            ",\"saved_id\":"+std::to_string(native_saved_id_.load())+
            ",\"source\":"+diagnostic_history::quote(selected>=0?"expression library":native_saved_id_.load()?"saved native face":"native scene")+
            ",\"material_replay\":"+(replay_state_.load()==native_face::ReplayState::geometry_and_materials?std::string("true"):std::string("false"));
    }
    std::string history_tongue_fields()const
    {
        std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(std::numeric_limits<float>::max_digits10);
        out<<"\"tongue_revision\":"<<history_tongue_revision_<<",\"tongue_extension_mm\":"<<tongue_controls_.extension_mm<<",\"tongue_degrees\":[";
        for(std::size_t i=0;i<tongue_controls_.angles.size();++i)
        {
            if(i)out<<',';out<<'[';
            for(unsigned axis=0;axis<3;++axis){if(axis)out<<',';out<<tongue_controls_.angles[i][axis];}
            out<<']';
        }
        out<<']';return out.str();
    }
    void history_applied(unsigned segment)noexcept
    {
        if(!diagnostic_history::recorder.enabled()||tongue_edit_active()||segment>=8)return;
        try
        {
            std::lock_guard lock(history_gate_);
            const std::array<std::uint64_t,3> key{epoch_.load(),history_selection_,history_tongue_revision_};
            if(key!=history_applied_key_){history_applied_key_=key;history_segments_=0;}
            if(history_segments_&(1u<<segment))return;
            history_segments_|=1u<<segment;
            diagnostic_history::record("expression_segment_applied",[&]{return history_fields()+","+history_tongue_fields()+
                ",\"segment\":"+std::to_string(segment)+",\"applied_segments\":"+std::to_string(history_segments_);});
        }
        catch(...){diagnostic_history::recorder.failure();}
    }
    std::string pending_native_name_,history_native_name_;
    std::uint64_t history_selection_=0,history_tongue_revision_=0;
    std::mutex history_gate_;std::array<std::uint64_t,3> history_applied_key_{};unsigned history_segments_=0;
    inline static thread_local Scope *active_scope_ = nullptr;
    inline static thread_local const native_face::deferred::Job *deferred_job_=nullptr;
    inline static Runtime *deferred_instance_=nullptr;
    DeferredJob deferred_original_=nullptr;
    bool deferred_attempted_=false,deferred_installed_=false;
    mutable SRWLOCK gate_ = SRWLOCK_INIT;
    std::uintptr_t base_ = 0;
    const body_pose::PoseView *poses_ = nullptr;
    std::size_t count_ = 0;
    Invoker downstream_ = nullptr;
    OwnerValidator owner_current_ = nullptr;
    DetailedOwnerValidator detailed_owner_ = nullptr;
    bool configured_ = false;
    native_face::Capture face_capture_;
    tongue::Controls tongue_controls_{};
    tongue::Prepared tongue_prepared_{};
    std::atomic<bool> tongue_changed_{false};
    std::atomic<std::uint32_t> tongue_epoch_{0};
    std::atomic<std::uint64_t> tongue_edit_until_{0};
    native_face::Recipe pending_native_{};
    std::uint64_t pending_native_id_=0;
    native_face::PreparedGeometry native_geometry_{};
    std::array<float,native_face::control_inputs.size()> native_materials_{};
    alignas(16) std::array<float,body_pose::control_count> native_controls_{};
    body_pose::PoseDescriptor native_descriptor_{};
    OwnerIdentity owner_{};
    std::atomic<bool> installed_{false}, frozen_{false};
    std::atomic<int> selected_{-1};
    std::atomic<std::uintptr_t> expected_skeleton_{0}, expected_root_{0};
    std::atomic<std::uint32_t> epoch_{1}, observed_segments_{0}, applied_segments_{0};
    std::atomic<std::uint64_t> pending_{0}, consumers_{0}, applied_{0}, rejected_{0};
    std::atomic<std::uint64_t> native_saved_id_{0};
    std::atomic<native_face::ReplayState> replay_state_{native_face::ReplayState::idle};
    bool material_attempted_=false;
    std::atomic<bool> material_installed_{false};
    inline static Runtime *material_instance_=nullptr;
    MaterialPublisher material_original_=nullptr;
    std::atomic<std::uint64_t> material_copies_{0},material_rejected_{0};
    std::atomic<std::uint64_t> invalidation_{0};
    mutable SRWLOCK failure_gate_=SRWLOCK_INIT;
    native_photo::FreezeFailure freeze_failure_{};
    OwnerIdentity invalidated_owner_{};
    OwnerFailure owner_failure_{};
    static constexpr std::uint32_t reset_intent = std::numeric_limits<std::uint32_t>::max();
    static constexpr std::uint32_t native_intent = reset_intent-1;
};
}
