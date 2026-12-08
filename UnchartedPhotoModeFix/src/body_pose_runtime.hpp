#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>
#include <atomic>
#include <cmath>
#include <limits>
#include "body_pose_commands.hpp"
#include "body_pose_base_cache.hpp"
#include "eye_gaze.hpp"
#include "expression_pose_runtime.hpp"
#include "cloth_pose_runtime.hpp"
#include "native_photo_freeze.hpp"
#include "cinematic_state.hpp"
#include "pose_editor.hpp"
#include "retained_breast_scale.hpp"
#include "character_motion.hpp"
#include <chrono>
#include <mutex>
#include "native_body_capture.hpp"
#include "pose_history_record.hpp"
#include "performance_capture.hpp"

namespace body_pose
{
// Exact supported Steam build only. The host verifies the executable identity
// before install; signatures below additionally guard both native hook sites.
// No layer is acquired or stolen. Commands only reference immutable DLL data.
class Runtime
{
public:
    struct OwnerSnapshot
    {
        std::uintptr_t indirect=0,player=0,animation=0,data=0,skeleton=0,hierarchy=0;
        std::uint32_t generation=0,epoch=0;
        bool frozen=false;
    };
    // Last observed identity, copied for later game-thread work. `frozen`
    // describes override state: release does not mean the actor disappeared.
    // Consumers must independently revalidate clocks/owner before mutation.
    OwnerSnapshot owner_snapshot() const
    {
        AcquireSRWLockShared(&lock_);
        OwnerSnapshot result{};
        result.epoch=epoch_.load(std::memory_order_acquire);
        result.frozen=frozen_.load(std::memory_order_acquire);
        const auto &owner=observed_owner_;
        result.indirect=owner.indirect;result.player=owner.player;result.animation=owner.animation;
        result.data=owner.data;result.skeleton=owner.skeleton;result.hierarchy=owner.hierarchy;
        result.generation=owner.generation;
        ReleaseSRWLockShared(&lock_);
        return result;
    }
    enum class UserPoseState : std::uint8_t { none, queued, applied, rejected };

    UserPoseState user_pose_state() const { return user_pose_state_.load(std::memory_order_acquire); }
    struct UserPoseReceipt
    {std::uint64_t serial=0,revision=0;UserPoseState state=UserPoseState::none;unsigned segments=0;};
    UserPoseReceipt user_pose_receipt()const
    {
        AcquireSRWLockShared(&lock_);
        const UserPoseReceipt receipt{user_pose_serial_,user_pose_revision_,user_pose_state_.load(),user_pose_segments_.load()};
        ReleaseSRWLockShared(&lock_);return receipt;
    }
    void cancel_user_pose(std::uint64_t serial)
    {
        AcquireSRWLockExclusive(&lock_);
        if(pending_user_pose_&&user_pose_serial_==serial)
        {
            pending_user_pose_.reset();pending_user_deadline_=0;
            // Space can publish release without this gate. Cancellation must
            // never erase that newer release command.
            auto pending=pending_.load();
            if(pending!=std::numeric_limits<std::uint64_t>::max())
                pending_.compare_exchange_strong(pending,0);
            user_pose_state_.store(UserPoseState::rejected);
        }
        ReleaseSRWLockExclusive(&lock_);
    }
    native_body::CaptureSnapshot game_pose_capture() const{return game_capture_.snapshot();}
    bool request_game_pose_capture(std::uint32_t epoch)
    {
        AcquireSRWLockShared(&lock_);
        const bool result=installed_&&frozen_&&selected_<0&&epoch==epoch_&&game_capture_.request(epoch);
        ReleaseSRWLockShared(&lock_);return result;
    }

    struct Snapshot
    {
        bool installed = false;
        bool frozen = false;
        int selected = -1;
        std::uint32_t epoch = 0;
        std::uint64_t produced = 0, evaluated = 0, suppressed = 0;
        std::uint64_t observed = 0;
        std::uint64_t native_skipped = 0, restored = 0, cached_phase = 0;
        std::uint64_t observed_base = 0, observed_fingers = 0;
        std::uint32_t base_phase = 0, finger_phase = 0;
        std::uint32_t last_phase = 0;
        EditResult last_edit = EditResult::no_group;
    };

    Runtime() = default;
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    // Configure once before hooks exist. Both features share the same validated
    // Chloe identity; eye tracking can also run when no body pose is selected.
    bool set_eye_gaze(eye_gaze::Runtime *runtime)
    {
        if (attempted_) return false;
        gaze_ = runtime;
        return true;
    }

    bool set_cloth_pose(cloth_pose::Runtime *runtime)
    {
        if (attempted_) return false;
        cloth_ = runtime;
        return true;
    }

    bool set_expressions(expression_pose::Runtime *runtime)
    {
        if (attempted_) return false;
        expressions_ = runtime;
        return true;
    }

    bool set_editor_sources(const std::string_view *ids, std::size_t count)
    {
        if (attempted_ || !ids || !count) return false;
        editor_source_ids_ = ids;
        editor_source_count_ = count;
        return true;
    }

    pose_editor::Snapshot editor_snapshot()
    {
        AcquireSRWLockShared(&lock_);
        auto result = editor_.snapshot();
        if (!frozen_.load() || result.session.epoch != epoch_.load() || result.session.pose != selected_.load())
            result.available = false;
        ReleaseSRWLockShared(&lock_);
        return result;
    }
    // Command/status consumers need the same lifetime check, but no marker
    // positions. Avoid solving all body/finger chains while holding the gate.
    pose_editor::StatusSnapshot editor_status()
    {
        AcquireSRWLockShared(&lock_);
        auto result = editor_.status_snapshot();
        if (!frozen_.load() || result.session.epoch != epoch_.load() || result.session.pose != selected_.load())
            result.available = false;
        ReleaseSRWLockShared(&lock_);
        return result;
    }
    // UI edits affect only the private workspace. Native consumption remains
    // guarded by this same complete-interpreter barrier and actor/clock checks.
    pose_editor::DragToken begin_editor_drag(pose_editor::Handle handle, pose_editor::CommandToken token)
    {
        AcquireSRWLockExclusive(&lock_);
        auto result = eligible_locked(token.session.pose) ? editor_.begin_drag(handle, token) : pose_editor::DragToken{};
        if (result) editor_drag_ = result;
        ReleaseSRWLockExclusive(&lock_);
        return result;
    }
    pose_editor::EditResult update_editor_drag(pose_editor::DragToken token, pose_editor::Vec3 target)
    {
        AcquireSRWLockExclusive(&lock_);
        auto result = eligible_locked(token.session.pose) ? editor_.update_drag(token, target) : pose_editor::EditResult{};
        ReleaseSRWLockExclusive(&lock_);
        return result;
    }
    bool set_editor_pin(pose_editor::CommandToken token,pose_editor::Handle handle,bool enabled)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.set_pin(token,handle,enabled);
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    bool finish_editor_drag(pose_editor::DragToken token, bool cancel)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result = eligible_locked(token.session.pose) &&
            (cancel ? editor_.cancel_drag(token) : editor_.commit_drag(token));
        if (result)
        {
            if(scale_drag_.id==token.id&&scale_drag_.session==token.session&&!cancel)refresh_retained_scale_locked();
            editor_drag_ = {};scale_drag_={};
            history_action_=cancel?"cancel_edit":"manual_edit";
            history_commit();
        }
        ReleaseSRWLockExclusive(&lock_);
        return result;
    }
    void cancel_editor_drag()
    {
        AcquireSRWLockExclusive(&lock_);
        if (editor_drag_) editor_.cancel_drag(editor_drag_);
        editor_drag_ = {};
        scale_drag_ = {};
        ReleaseSRWLockExclusive(&lock_);
    }
    bool undo_editor(pose_editor::CommandToken token, bool reset = false)
    {
        AcquireSRWLockExclusive(&lock_);
        const auto before=editor_scale_factors_locked();
        const bool result = eligible_locked(token.session.pose) && (reset ? editor_.reset(token) : editor_.undo(token));
        if(result&&before!=editor_scale_factors_locked())refresh_retained_scale_locked();
        if(result)history_action_=reset?"reset":"undo";
        if(result)history_commit();
        ReleaseSRWLockExclusive(&lock_);
        return result;
    }
    bool export_editor(pose_editor::CommandToken token, std::string_view name, bool custom, pose_editor::Record &out)
    {
        AcquireSRWLockShared(&lock_);
        const bool result = eligible_locked(token.session.pose) && editor_.export_record(token, name, custom, out);
        ReleaseSRWLockShared(&lock_);
        return result;
    }
    pose_editor::RotationView editor_rotation_view(std::uint16_t input)
    {
        AcquireSRWLockShared(&lock_);
        auto result=editor_.rotation_view(input);
        if (!frozen_.load())result.available=false;
        ReleaseSRWLockShared(&lock_);
        return result;
    }
    pose_editor::ScaleView editor_scale_view(std::uint16_t input)
    {
        AcquireSRWLockShared(&lock_);
        auto result=editor_.scale_view(input);
        if(!frozen_.load())result.available=false;
        ReleaseSRWLockShared(&lock_);return result;
    }
    pose_editor::DragToken begin_editor_scale(pose_editor::CommandToken token,std::uint16_t input)
    {
        AcquireSRWLockExclusive(&lock_);
        auto result=eligible_locked(token.session.pose)?editor_.begin_scale_edit(token,input):pose_editor::DragToken{};
        if(result){editor_drag_=result;scale_drag_=result;}
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    bool update_editor_scale(pose_editor::DragToken token,float percent)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.update_scale_edit(token,percent);
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    bool match_other_editor_scale(pose_editor::CommandToken token,std::uint16_t input)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.match_other_scale(token,input);
        if(result){refresh_retained_scale_locked();history_action_="match_breast_scale";history_commit();}
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    bool rotate_editor_joint(pose_editor::CommandToken token,std::uint16_t input,unsigned axis,float degrees)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose) && editor_.rotate_joint(token,input,axis,degrees);
        if(result)history_action_="manual_edit";
        if(result)history_commit();
        ReleaseSRWLockExclusive(&lock_);
        return result;
    }

    bool apply_hand_pose(pose_editor::CommandToken token,hand_poses::Side side,std::size_t preset,bool reset=false)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.apply_hand_pose(token,side,preset,reset);
        if(result){history_action_=reset?"reset_hand_pose":"hand_pose";history_commit();}
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    bool set_hand_pose_lock(pose_editor::CommandToken token,unsigned hand,bool enabled)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.set_hand_pose_lock(token,hand,enabled);
        if(result){history_action_=enabled?"lock_hand_shape":"unlock_hand_shape";history_commit();}
        ReleaseSRWLockExclusive(&lock_);return result;
    }

    bool set_editor_joint_limits(pose_editor::CommandToken token,bool enabled)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.set_joint_limits(token,enabled);
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    std::optional<pose_editor::JointLimits> editor_joint_limits(std::uint16_t input)
    {
        AcquireSRWLockShared(&lock_);
        auto value=frozen_.load()?editor_.joint_limits(input):std::nullopt;
        ReleaseSRWLockShared(&lock_);return value;
    }
    bool set_editor_joint_limit_enabled(pose_editor::CommandToken token,std::uint16_t input,bool enabled)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.set_joint_limit_enabled(token,input,enabled);
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    bool set_editor_joint_limits(pose_editor::CommandToken token,std::uint16_t input,const pose_editor::JointLimits &value)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.set_joint_limits(token,input,value);
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    pose_editor::DragToken begin_editor_rotation(pose_editor::CommandToken token,std::uint16_t input,unsigned axis)
    {
        AcquireSRWLockExclusive(&lock_);
        auto result=eligible_locked(token.session.pose)?editor_.begin_rotation_edit(token,input,axis):pose_editor::DragToken{};
        if(result)editor_drag_=result;
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    bool update_editor_rotation(pose_editor::DragToken token,float degrees)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool result=eligible_locked(token.session.pose)&&editor_.update_rotation_edit(token,degrees);
        ReleaseSRWLockExclusive(&lock_);return result;
    }

    bool request_user_pose(std::size_t index, const pose_editor::Record &record, std::uint32_t epoch,
                           std::uint64_t deadline=0,std::uint64_t *serial=nullptr,
                           const pose_editor::CommandToken *expected=nullptr)
    {
        AcquireSRWLockExclusive(&lock_);
        const auto editor_state=editor_.status_snapshot();
        const bool valid = installed_.load() && frozen_.load() && valid_index(static_cast<int>(index)) &&
            epoch == epoch_.load() && record.source.id == source_id(static_cast<int>(index)) &&
            (!deadline||GetTickCount64()<deadline) &&
            (!expected||(!pending_.load()&&expected->session.epoch==epoch&&expected->session.pose==selected_.load()&&
                !editor_state.dragging&&expected->revision==(editor_state.available?editor_state.revision:0)));
        if (valid)
        {
            pending_user_pose_ = record;
            pending_user_deadline_=deadline;
            ++user_pose_serial_;user_pose_segments_.store(0);user_pose_revision_=0;
            if(serial)*serial=user_pose_serial_;
            user_pose_state_.store(UserPoseState::queued, std::memory_order_release);
            pending_.store((std::uint64_t{epoch} << 32) | (index+1), std::memory_order_release);
        }
        ReleaseSRWLockExclusive(&lock_);
        return valid;
    }

    // Facial consumers reuse this authoritative guarded owner resolver. It
    // acquires no body gate and is safe under an earlier facial consumer gate.
    static bool current_face_owner(const eye_gaze::OwnerIdentity &expected)
    {
        Owner current{};
        return instance_ && instance_->read_owner(current,nullptr,expected.cinematic_node,
            expected.cinematic_generation) && face_identity(current) == expected;
    }

    bool motion_enabled() const { return motion_enabled_.load(std::memory_order_acquire); }
    int motion_intensity() const { return motion_intensity_.load(std::memory_order_relaxed); }
    void set_motion_intensity(int percent) { motion_intensity_.store(std::clamp(percent,0,200),std::memory_order_relaxed); }
    void set_motion_enabled(bool enabled)
    {
        std::lock_guard guard(motion_mutex_);
        if (motion_enabled_.exchange(enabled) != enabled) motion_.reset();
    }
    void next_motion_frame(bool aiming)
    {
        motion_aiming_.store(aiming,std::memory_order_relaxed);
        if (motion_enabled()) motion_frame_.fetch_add(1, std::memory_order_relaxed);
    }

    void apply_motion_after_solve(void *processing)
    {
        if (!motion_enabled() || !installed_.load(std::memory_order_acquire)) return;
        const auto address = reinterpret_cast<std::uintptr_t>(processing);
        std::uintptr_t segment=0, hierarchy=0, context=0, root=0, output=0;
        std::array<std::uint16_t, 16> descriptor{};
        std::uint32_t segment_offset=0;
        if (!read(address+0x38,segment) || !read(segment,descriptor) || descriptor[0]!=0 ||
            descriptor[8]!=205 || descriptor[9]!=89 || !read(address+0x28,hierarchy) ||
            !read(hierarchy+0x2c,segment_offset) || segment_offset<64 || segment_offset>65536 ||
            segment!=hierarchy+segment_offset || !read(address+8,context) || !read(context+0x10,root)) return;
        Owner owner{};
        if (!read_owner(owner,nullptr,0,0,OwnerUse::locomotion) || owner.hierarchy!=hierarchy || owner.data+0x1c0!=root) return;
        std::lock_guard guard(motion_mutex_);
        if (!motion_enabled()) return;
        if (frozen_now()) { motion_.reset(); return; }
        using Joint = cloth_pose::SolvedJoint;
        std::array<float,16> transform{};
        if (!read(root,transform) || !read(address+0x58,output) || (output&15) ||
            !writable(output,206*sizeof(Joint))) return;
        // Output zero is the identity sentinel. Each named joint occupies one
        // affine record. Four weighted joints translate. Only the two rear helpers can also pitch for a shot.
        auto *solved = reinterpret_cast<Joint *>(output)+1;
        chloe::Regions positions{};
        for (size_t i=0; i<positions.size(); ++i)
        {
            const auto &v=solved[chloe::motion_joints[i]].values;
            positions[i]={v[3],v[7],v[11]};
        }
        // Named segment-zero joints r_hand_prop_attachment and spined.
        const auto &grip=solved[41].values;
        const auto &chest=solved[29].values;
        const chloe::Vec3 grip_from_chest{grip[3]-chest[3],grip[7]-chest[7],grip[11]-chest[11]};
        const auto now=std::chrono::steady_clock::now().time_since_epoch();
        const int intensity=motion_intensity();
        const auto hip_axis=positions[2]-positions[3];
        const chloe::Vec3 center=(positions[2]+positions[3])*.5;
        const chloe::Vec3 torso=chloe::Vec3{chest[3],chest[7],chest[11]}-center;
        if (!motion_.apply(owner.data,owner.generation,motion_frame_.load(std::memory_order_relaxed),
                           std::chrono::duration<double>(now).count(),transform,positions,intensity,motion_aiming_.load(std::memory_order_relaxed) ? &grip_from_chest : nullptr,&torso)) return;
        const auto ripple=motion_.ripple_pose(intensity);
        for (size_t i=0; i<positions.size(); ++i)
        {
            auto &v=solved[chloe::motion_joints[i]].values;
            v[3]=static_cast<float>(positions[i].x);
            v[7]=static_cast<float>(positions[i].y);
            v[11]=static_cast<float>(positions[i].z);
            if (i>=2) chloe::apply_ripple_frame(v,hip_axis,torso,ripple,i==2 ? -1. : 1.);
        }
    }

    retained_breast_scale::Setting retained_scale() const{return retained_scale_.setting();}
    bool retain_editor_scale(bool enabled)
    {
        AcquireSRWLockExclusive(&lock_);
        const auto state=editor_.status_snapshot();
        bool result=false;
        if(!enabled)result=retained_scale_.set({});
        else if(!state.dragging&&eligible_locked(state.session.pose))
            result=retained_scale_.set({true,editor_scale_factors_locked()});
        ReleaseSRWLockExclusive(&lock_);return result;
    }
    void configure_retained_scale(eye_gaze::Runtime::HierarchyInvoker downstream)
    {
        // Retired hip-volume correction is intentionally absent from this chain.
        retained_scale_.configure(&current_scale_owner,downstream);
    }
    static void *invoke_retained_scale(void *result,void *processing,eye_gaze::Runtime::Evaluator original)
    {
        if(!instance_)return original(result,processing);
        return instance_->observe_game_pose(result,processing,original);
    }
    static bool current_scale_owner(std::uintptr_t hierarchy,std::uintptr_t root)
    {
        auto *r=instance_;
        // A selected frozen pose already owns its explicit scales. Apply the
        // retained percentage only to fresh native playback/photo inputs.
        if(!r||!r->installed_.load()||(r->selected_.load()>=0&&r->frozen_now()))return false;
        Owner current{};
        return r->read_owner(current)&&current.hierarchy==hierarchy&&current.data+0x1C0==root;
    }
    static bool current_face_owner_diagnostic(const eye_gaze::OwnerIdentity &expected,
                                              expression_pose::OwnerFailure &failure)
    {
        failure={};
        if(!instance_){failure.code=expression_pose::OwnerFailureCode::unavailable;return false;}
        Owner current{};
        if(!instance_->read_owner(current,&failure,expected.cinematic_node,expected.cinematic_generation))return false;
        const auto actual=face_identity(current);
        const auto same=[&](std::uintptr_t address,auto value,auto wanted)
        {
            if(value==wanted)return true;
            failure={expression_pose::OwnerFailureCode::mismatch,static_cast<std::uint8_t>(sizeof(value)),
                address,static_cast<std::uint64_t>(value),static_cast<std::uint64_t>(wanted)};
            return false;
        };
        return same(current.animation+0x20,actual.data,expected.data) &&
            same(current.data+0x18,actual.skeleton,expected.skeleton) &&
            same(current.skeleton+0x40,actual.hierarchy,expected.hierarchy) &&
            same(instance_->base_+0x3EEBE88,actual.player_generation,expected.player_generation) &&
            same(current.cinematic_manager+0x88,actual.cinematic_node,expected.cinematic_node) &&
            same(current.cinematic_manager+0x90,actual.cinematic_generation,expected.cinematic_generation);
    }

    // This instance and every supplied array must remain alive for the pinned
    // module's lifetime. Install once during the host's startup hook transaction.
    bool install(std::uintptr_t base, std::size_t image_size, const PoseView *poses, std::size_t count)
    {
        if (attempted_) return installed_.load() && base == base_;
        attempted_ = true;
        if (instance_ || !base || image_size < 0x6C66480 || !valid_library(poses, count))
            return fail("Body pose library or image identity did not validate.");
        constexpr std::array<std::uint8_t, 16> producer_signature{
            0x4C,0x8B,0xDC,0x53,0x56,0x41,0x55,0x41,0x56,0x48,0x81,0xEC,0xE8,0x08,0x00,0x00};
        constexpr std::array<std::uint8_t, 12> interpreter_signature{
            0x40,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57};
        constexpr std::array<std::uint8_t, 10> evaluator_signature{
            0x4C,0x89,0x4C,0x24,0x20,0x56,0x48,0x83,0xEC,0x60};
        std::array<std::uint8_t, 16> a{};
        std::array<std::uint8_t, 12> b{};
        std::array<std::uint8_t, 10> c{};
        if (!read(base + producer_rva, a) || a != producer_signature ||
            !read(base + interpreter_rva, b) || b != interpreter_signature ||
            !read(base + evaluator_rva, c) || c != evaluator_signature)
            return fail("Body pose native signatures did not validate; no hooks changed.");
        const auto initialized = MH_Initialize();
        if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED)
            return fail("Body pose could not initialize the existing hook library.");
        auto *producer = reinterpret_cast<void *>(base + producer_rva);
        auto *interpreter = reinterpret_cast<void *>(base + interpreter_rva);
        auto *evaluator = reinterpret_cast<void *>(base + evaluator_rva);
        if (MH_CreateHook(producer, reinterpret_cast<void *>(&produce_hook), reinterpret_cast<void **>(&produce_)) != MH_OK)
            return fail("Body pose producer hook preparation failed.");
        if (MH_CreateHook(interpreter, reinterpret_cast<void *>(&interpret_hook), reinterpret_cast<void **>(&interpret_)) != MH_OK)
        {
            MH_RemoveHook(producer);
            return fail("Body pose interpreter hook preparation failed.");
        }
        if (MH_CreateHook(evaluator, reinterpret_cast<void *>(&evaluate_hook), reinterpret_cast<void **>(&evaluate_)) != MH_OK)
        {
            MH_RemoveHook(interpreter);
            MH_RemoveHook(producer);
            return fail("Body pose native-input capture hook preparation failed.");
        }
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&produce_hook), &pinned))
        {
            MH_RemoveHook(evaluator);
            MH_RemoveHook(interpreter);
            MH_RemoveHook(producer);
            return fail("Body pose could not pin its module; no hooks enabled.");
        }
        base_ = base;
        poses_ = poses;
        count_ = count;
        instance_ = this;
        // The consumption gate must exist before any custom command is emitted.
        if (MH_EnableHook(evaluator) != MH_OK || MH_EnableHook(interpreter) != MH_OK || MH_EnableHook(producer) != MH_OK)
        {
            MH_DisableHook(producer);
            MH_DisableHook(interpreter);
            MH_DisableHook(evaluator);
            return fail("Body pose hook activation failed; selection remains disabled.");
        }
        installed_.store(true, std::memory_order_release);
        error_ = nullptr;
        return true;
    }

    // UI threads publish intent only. Actual selection and actor ownership are
    // accepted on the native Photo update thread after proving the clocks frozen.
    bool request(std::size_t index, std::uint32_t observed_epoch)
    {
        AcquireSRWLockExclusive(&lock_);
        const bool valid = installed_.load() && index < count_ && frozen_.load() && observed_epoch == epoch_.load();
        if (valid)
        {
            pending_user_pose_.reset();
            user_pose_state_.store(UserPoseState::none, std::memory_order_release);
            pending_.store((std::uint64_t{observed_epoch} << 32) | (index + 1), std::memory_order_release);
        }
        ReleaseSRWLockExclusive(&lock_);
        return valid;
    }

    // UI release is intent, too. The update thread owns the actual release.
    void request_release() { pending_.store(std::numeric_limits<std::uint64_t>::max(), std::memory_order_release); }

    // Host calls synchronously BEFORE releasing any Photo pause contribution,
    // and on Photo exit. No original animation state needs restoring: it was
    // never modified. The exclusive gate waits for any already-started complete
    // interpreter (including blend/skinning); queued commands then get no mask.
    void release()
    {
        AcquireSRWLockExclusive(&lock_);
        history_release("playback_or_photo_exit");
        epoch_.fetch_add(1, std::memory_order_acq_rel);
        pending_.store(0, std::memory_order_release);
        frozen_.store(false, std::memory_order_release);
        selected_.store(-1, std::memory_order_release);
        editor_.release();
        game_capture_.invalidate();
        editor_drag_ = {};
        pending_user_pose_.reset();
        user_pose_state_.store(UserPoseState::none, std::memory_order_release);
        owner_ = {};
        ReleaseSRWLockExclusive(&lock_);
    }

    // Call once each native Photo update, including entry/exit. A thaw, changed
    // actor generation, hierarchy, or cinematic owner discards the selection.
    // A later pause cannot reapply it without a fresh request.
    // The host supplies its nonblocking callback-lifetime check. It is evaluated
    // under each publication gate, after any consumer wait. Explicit nullptr is
    // reserved for isolated/core callers that own their own lifecycle.
    void synchronize(bool (*publication_allowed)())
    {
        performance_capture::Scope timing(performance_capture::Site::body_sync);
        if (!installed_.load(std::memory_order_acquire)) return;
        Owner current{};
        AcquireSRWLockExclusive(&lock_);
        if (publication_allowed && !publication_allowed())
        { ReleaseSRWLockExclusive(&lock_); return; }
        // The previous scene token belongs to this gate. Native reads neither
        // acquire a game lock nor call an engine method while it is held.
        const bool eligible = frozen_now() && read_owner(current,nullptr,
            observed_owner_.cinematic_node,observed_owner_.cinematic_generation);
        auto request = pending_.exchange(0, std::memory_order_acq_rel);
        auto user_pose = std::move(pending_user_pose_);
        pending_user_pose_.reset();
        // A copied saved record is only applied after all source and protected
        // field checks succeed on this native boundary. Publish rejection for
        // discarded requests too; the UI must never label the original as a
        // successfully loaded custom pose.
        if (user_pose) user_pose_state_.store(UserPoseState::rejected, std::memory_order_release);
        // External senders cannot leave an expired pose waiting to apply after
        // a stalled Photo callback resumes. Ordinary UI requests have no lease.
        if(user_pose&&request!=std::numeric_limits<std::uint64_t>::max()&&
           pending_user_deadline_&&GetTickCount64()>=pending_user_deadline_)
        {user_pose.reset();request=0;}
        pending_user_deadline_=0;
        const bool changed_owner = observed_owner_.player && !(current == observed_owner_);
        const bool release_requested = request == std::numeric_limits<std::uint64_t>::max();
        std::optional<pose_editor::HandPoseLocks> retained_hands;
        if (!eligible || changed_owner || release_requested)
        {
            history_release(release_requested?"release":changed_owner?"actor_changed":"scene_thawed");
            if (frozen_.load() || selected_.load() >= 0 || request) epoch_.fetch_add(1, std::memory_order_acq_rel);
            selected_.store(-1, std::memory_order_release);
            owner_ = {};
            editor_.release();
        }
        observed_owner_ = eligible ? current : Owner{};
        observed_data_.store(observed_owner_.data, std::memory_order_release);
        frozen_.store(eligible, std::memory_order_release);
        // A request arriving during the old actor's destruction is discarded.
        const auto requested_epoch = static_cast<std::uint32_t>(request >> 32);
        const auto requested_slot = static_cast<std::uint32_t>(request);
        bool accepted_selection = false;
        if (eligible && !changed_owner && !release_requested && requested_slot > 0 && valid_index(static_cast<int>(requested_slot-1)) &&
            requested_epoch == epoch_.load(std::memory_order_acquire))
        {
            owner_ = current;
            selected_.store(static_cast<int>(requested_slot - 1), std::memory_order_release);
            // Re-selecting the original is an explicit reset, even at the same
            // index. The immutable source never contains a previous edit.
            // Copy locks only for this accepted replacement, not every frame.
            // A thaw/release/owner change above has already retired them.
            retained_hands=editor_.hand_pose_locks();
            editor_.release();
            accepted_selection = true;
            ++history_selection_;history_name_.clear();history_custom_=false;history_action_="select_pose";
        }
        const int selection = selected_.load();
        pose_editor::Matrix root{};
        std::uintptr_t native_cache=0;
        JointParams native_root{};
        game_capture_.update(eligible&&selection<0,epoch_.load());
        if (eligible && valid_index(selection) && (selection==native_body::pose_index || static_cast<std::size_t>(selection)<editor_source_count_) &&
            read(current.data+0x1C0, root) && read(current.data+0x100,native_cache) &&
            read(native_cache,native_root) && pose_editor::editor_root(root,
                descriptor(selection)->joints[0],native_root,root))
        {
            std::array<pose_editor::Quat,2> supplemental{};std::array<float,2> supplemental_scales{};bool supplemental_valid=true;
            for(unsigned i=0;i<pose_editor::rig::supplemental_inputs.size();++i)
            {
                JointParams value{};
                supplemental_valid=read(native_cache+pose_editor::rig::supplemental_inputs[i]*sizeof(JointParams),value)&&supplemental_valid;
                supplemental[i]=pose_editor::rotation(value);
                supplemental_scales[i]=value.values[0];
                supplemental_valid=pose_editor::valid_quaternion(supplemental[i])&&pose_editor::uniform_scale(value)&&supplemental_valid;
            }
            editor_.synchronize({epoch_.load(), selection}, descriptor(selection), root, source_id(selection),
                                supplemental_valid?&supplemental:nullptr,false,
                                supplemental_valid?&supplemental_scales:nullptr,
                                retained_hands?&*retained_hands:nullptr); // User default: no joint limits.
            if (user_pose && accepted_selection)
            {
                bool applied=editor_.import_record(editor_.status_snapshot().token(), *user_pose);
                if(applied&&selection==native_body::pose_index)
                    applied=editor_.adopt_native_starting_pose(editor_.status_snapshot().token());
                if(!applied&&selection==native_body::pose_index)
                {editor_.release();selected_.store(-1);owner_={};}
                user_pose_state_.store(applied?UserPoseState::applied:UserPoseState::rejected,std::memory_order_release);
                if(applied)
                {
                    user_pose_revision_=editor_.status_snapshot().revision;
                    history_name_=std::move(user_pose->name);history_custom_=user_pose->custom;
                    history_action_="select_saved_pose";
                }
            }
        }
        else editor_.release();
        if(accepted_selection)
            diagnostic_history::record("pose_selection_accepted",[&]{return history_identity()+
                ",\"import_rejected\":"+(user_pose&&user_pose_state_.load()!=UserPoseState::applied?"true":"false");});
        const auto editor_state = editor_.status_snapshot();
        ReleaseSRWLockExclusive(&lock_);
        // Consumer order is gaze -> expression -> body -> attachments. Drop
        // the body gate before publishing either facial feature's owner.
        const auto face_owner = face_identity(current);
        if (gaze_)
        {
            gaze_->synchronize(eligible, face_owner, publication_allowed);
        }
        if (expressions_) expressions_->synchronize(eligible, face_owner, publication_allowed);
        if (cloth_)
        {
            const cloth_pose::Owner cloth_owner{current.player, current.data, current.hierarchy, current.generation};
            cloth_->synchronize(eligible, cloth_owner, epoch_.load(std::memory_order_acquire),
                                selected_.load(std::memory_order_acquire), publication_allowed);
            cloth_->synchronize_edit(editor_state.available ? editor_state.revision : 0, editor_state.dragging,
                                     publication_allowed);
        }
    }

    Snapshot snapshot() const
    {
        return {installed_.load(), frozen_.load(), selected_.load(), epoch_.load(), produced_.load(),
                evaluated_.load(), suppressed_.load(), observed_.load(), native_skipped_.load(), restored_.load(),
                cached_phase_.load(), observed_base_.load(), observed_fingers_.load(), base_phase_.load(), finger_phase_.load(),
                last_phase_.load(), last_edit_.load()};
    }
    const char *error() const { return error_; }

private:
    bool valid_index(int index) const
    {return index==native_body::pose_index || (index>=0&&static_cast<std::size_t>(index)<count_);}
    const PoseDescriptor *descriptor(int index) const
    {return index==native_body::pose_index?&native_body::source:poses_[index].descriptor;}
    std::string_view source_id(int index) const
    {return index==native_body::pose_index?native_body::source_id:
        (index>=0&&static_cast<std::size_t>(index)<editor_source_count_?editor_source_ids_[index]:std::string_view{});}
    struct CaptureScope {std::uintptr_t context=0,hierarchy=0;unsigned segment=0;std::uint64_t frame=0;std::uint32_t epoch=0;};
    inline static thread_local const CaptureScope *capture_scope_=nullptr;
    template<class Consumer>std::uint32_t with_game_capture(const void *context,unsigned segment,
        const std::uint32_t *commands,std::uint32_t words,Consumer &&consume)
    {
        if((segment!=0&&segment!=2)||!game_capture_.active()||capture_scope_)return consume();
        AcquireSRWLockShared(&lock_);
        struct Unlock{SRWLOCK &gate;~Unlock(){ReleaseSRWLockShared(&gate);}} unlock{lock_};
        std::uintptr_t skeleton=0,root=0;Owner current{};
        const auto address=reinterpret_cast<std::uintptr_t>(context);
        if(selected_>=0||!frozen_now()||!read_owner(current,nullptr,observed_owner_.cinematic_node,observed_owner_.cinematic_generation)||
           !(current==observed_owner_)||!read(address,skeleton)||skeleton!=current.skeleton||
           !read(address+0x10,root)||root!=current.data+0x1C0)return consume();
        const auto output=native_face::deferred::read_output(commands,words,segment);
        if(!output.cache||output.lock!=current.data+0x220){game_capture_.reject();return consume();}
        const CaptureScope scope{address,current.hierarchy,segment,output.cache,epoch_.load()};
        capture_scope_=&scope;
        struct ClearScope{~ClearScope(){capture_scope_=nullptr;}} clear;
        const auto result=consume();
        Owner after{};
        if(!frozen_now()||!read_owner(after,nullptr,current.cinematic_node,current.cinematic_generation)||!(after==current))
            game_capture_.invalidate();
        return result;
    }
    __attribute__((noinline)) void *observe_game_pose(void *result,void *processing,eye_gaze::Runtime::Evaluator original)
    {
        const auto *scope=capture_scope_;
        if(!scope||!game_capture_.active())return retained_scale_.invoke(result,processing,original);
        const auto address=reinterpret_cast<std::uintptr_t>(processing);
        std::uintptr_t context=0,hierarchy=0,segment=0,input=0;
        std::uint32_t offset=0,bind_offset=0;
        std::array<std::uint16_t,16> fields{};
        alignas(16) std::array<JointParams,205> joints{};
        const auto &group=expression_pose::layout::segments[scope->segment];
        bool valid=read(address+8,context)&&context==scope->context&&
            read(address+0x28,hierarchy)&&hierarchy==scope->hierarchy&&
            read(hierarchy+0x2C,offset)&&offset>=64&&offset<=65536&&
            read(address+0x38,segment)&&segment==hierarchy+offset+scope->segment*32&&
            read(segment,fields)&&fields[0]==group.named_start&&fields[8]==group.named_count&&fields[9]==group.direct_count&&
            read(address+0x50,input)&&input>=0x10000&&!(input&15);
        SIZE_T copied=0;
        if(valid)valid=ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(input),joints.data(),
            group.named_count*sizeof(JointParams),&copied)&&copied==group.named_count*sizeof(JointParams);
        if(valid&&scope->segment==0)
        {
            alignas(16) pose_editor::Joints binds{};
            valid=read(hierarchy+0x20,bind_offset)&&bind_offset>=64&&bind_offset<=1048576&&
                read(hierarchy+bind_offset,binds)&&std::memcmp(binds.data(),native_body::bind_joints.data(),sizeof(binds))==0;
        }
        const auto returned=retained_scale_.invoke(result,processing,original);
        if(valid&&scope->segment==0)
        {
            const auto retained=retained_scale_.setting();
            if(retained.enabled)for(unsigned side=0;side<2;++side)
            {
                auto &joint=joints[pose_editor::rig::supplemental_inputs[side]];
                const float scale=joint.values[0]*retained.factors[side];
                if(!pose_editor::valid_scale(scale)){valid=false;break;}
                pose_editor::scale(joint,scale);
            }
        }
        if(valid)game_capture_.observe(scope->epoch,scope->segment,scope->frame,{joints.data(),group.named_count});
        else game_capture_.reject();
        return returned;
    }
    std::array<float,2> editor_scale_factors_locked() const
    {
        std::array<float,2> result{};
        for(unsigned side=0;side<2;++side)
        {
            const auto view=editor_.scale_view(pose_editor::rig::supplemental_inputs[side]);
            if(!view.available)return {};
            result[side]=1+view.percent/100;
        }
        return result;
    }
    void refresh_retained_scale_locked()
    {if(retained_scale_.setting().enabled)retained_scale_.set({true,editor_scale_factors_locked()});}
    friend struct PublicationTestAccess;
    static constexpr std::uintptr_t producer_rva = 0x1A8FCF0;
    static constexpr std::uintptr_t interpreter_rva = 0x1AB97C0;
    static constexpr std::uintptr_t evaluator_rva = 0x217D280;
    using Producer = void (*)(CommandList *, const void *, std::uint32_t);
    using Interpreter = std::uint32_t (*)(std::uint32_t *, std::uint32_t, void *, std::uint32_t, void *, void *, void *);
    using Evaluator = void *(*)(void *, void *, std::uint32_t, const JointParams *, const float *, const std::uint8_t *);

    struct Owner
    {
        std::uintptr_t indirect = 0, player = 0, animation = 0, data = 0, skeleton = 0, hierarchy = 0;
        std::uint32_t generation = 0;
        std::uintptr_t cinematic_manager = 0, cinematic_node = 0;
        std::uint32_t cinematic_generation = 0;
        bool operator==(const Owner &) const = default;
    };

    static eye_gaze::OwnerIdentity face_identity(const Owner &owner)
    {
        return {owner.data, owner.skeleton, owner.hierarchy, owner.generation,
                owner.cinematic_node, owner.cinematic_generation};
    }

    template<class T> static bool read(std::uintptr_t address, T &value)
    {
        SIZE_T copied = 0;
        return address >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address),
               &value, sizeof(value), &copied) && copied == sizeof(value);
    }
    static bool writable(std::uintptr_t address, std::size_t size)
    {
        MEMORY_BASIC_INFORMATION m{};
        if (!address || VirtualQuery(reinterpret_cast<void *>(address), &m, sizeof(m)) != sizeof(m) ||
            m.State != MEM_COMMIT || (m.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const auto access = m.Protect & 0xFF;
        if (access != PAGE_READWRITE && access != PAGE_WRITECOPY &&
            access != PAGE_EXECUTE_READWRITE && access != PAGE_EXECUTE_WRITECOPY) return false;
        const auto start = reinterpret_cast<std::uintptr_t>(m.BaseAddress);
        return address >= start && address - start <= m.RegionSize && size <= m.RegionSize - (address - start);
    }

    bool frozen_now() const
    {
        return native_photo::strictly_frozen(base_);
    }

    enum class OwnerUse { photo_pose, locomotion };
    bool read_owner(Owner &o,expression_pose::OwnerFailure *failure=nullptr,
                    std::uintptr_t owned_scene=0,std::uint32_t owned_scene_generation=0,
                    OwnerUse use=OwnerUse::photo_pose) const
    {
        performance_capture::Scope timing(performance_capture::Site::body_owner);
        // Optional failure output is captured from these same original reads;
        // no diagnostic retry can replace a transient failure with a later value.
        if(failure)*failure={};
        const auto take=[&](std::uintptr_t address,auto &value)
        {
            if(read(address,value))return true;
            if(failure)*failure={expression_pose::OwnerFailureCode::read,
                static_cast<std::uint8_t>(sizeof(value)),address,0,0};
            return false;
        };
        const auto same=[&](std::uintptr_t address,auto value,auto expected)
        {
            if(value==expected)return true;
            if(failure)*failure={expression_pose::OwnerFailureCode::mismatch,
                static_cast<std::uint8_t>(sizeof(value)),address,
                static_cast<std::uint64_t>(value),static_cast<std::uint64_t>(expected)};
            return false;
        };
        const auto nonzero=[&](std::uintptr_t address,auto value)
        {
            if(value)return true;
            if(failure)*failure={expression_pose::OwnerFailureCode::zero_identity,
                static_cast<std::uint8_t>(sizeof(value)),address,0,0};
            return false;
        };
        std::uintptr_t vtable = 0, hierarchy2 = 0, skeleton2 = 0;
        std::uint32_t generation = 0, type = 0;
        std::array<std::uint8_t, 24> header{};
        if (!take(base_ + 0x3EEBE80, o.indirect) || !take(base_ + 0x3EEBE88, o.generation) ||
            !nonzero(base_+0x3EEBE88,o.generation) || !take(o.indirect + 8, o.player) || !take(o.player + 0xBC, generation) ||
            !same(o.player+0xBC,generation,o.generation) || !take(o.player, vtable) || !same(o.player,vtable,base_+0x2A4BFE8) ||
            // Chapter 2's no-scarf outfit publishes the same 4B0F5DE3 body
            // hierarchy. Keep every hierarchy/segment/owner guard below;
            // this does not enable its different cloth/accessory hierarchy.
            !take(o.player + 0x170, type) || !same(o.player+0x170,type,type==0x1AF14BC6u?0x1AF14BC6u:0x3F334972u) ||
            !take(o.player + 0x1A0, o.animation) || !take(o.animation + 0x20, o.data) ||
            !take(o.data + 0x18, o.skeleton) || !take(o.skeleton + 0x40, o.hierarchy) ||
            !take(o.data + 0x20, hierarchy2) || !same(o.data+0x20,hierarchy2,o.hierarchy) ||
            !take(o.data + 0xF0, skeleton2) || !same(o.data+0xF0,skeleton2,o.skeleton) ||
            !take(o.hierarchy, header)) return false;
        std::uint32_t id = 0;
        std::uint16_t named = 0, input = 0, controls = 0;
        std::memcpy(&id, header.data() + 4, 4);
        std::memcpy(&named, header.data() + 0x10, 2);
        std::memcpy(&input, header.data() + 0x12, 2);
        std::memcpy(&controls, header.data() + 0x14, 2);
        if (!same(o.hierarchy+4,id,hierarchy_id) || !same(o.hierarchy+0x10,named,651u) ||
            !same(o.hierarchy+0x12,input,joint_count) || !same(o.hierarchy+0x14,controls,27u) ||
            !same(o.hierarchy+0x16,header[0x16],8u))
            return false;
        const auto player_still_current=[&] {
            std::uintptr_t confirmed=0, player=0;
            std::uint32_t gen=0;
            return take(base_+0x3EEBE80,confirmed) && same(base_+0x3EEBE80,confirmed,o.indirect) &&
                take(base_+0x3EEBE88,gen) && same(base_+0x3EEBE88,gen,o.generation) &&
                take(o.indirect+8,player) && same(o.indirect+8,player,o.player) &&
                take(o.player+0xBC,gen) && same(o.player+0xBC,gen,o.generation);
        };
        // A locomotion solve belongs to the player hierarchy. The independently
        // published Photo Mode cinematic handle can be empty between updates.
        if (use==OwnerUse::locomotion) return player_still_current();
        if (!take(base_ + 0x6C66478, o.cinematic_manager) || !nonzero(base_+0x6C66478,o.cinematic_manager)) return false;
        struct Publication
        {
            std::uintptr_t node=0;
            std::uint32_t generation=0;
            std::uint8_t previous_alive=0;
            std::int64_t timestamp=0;
            bool operator==(const Publication &) const = default;
        };
        const auto publication=[&](Publication &p)
        {
            // One copy keeps pointer/generation and their publication marker
            // together. Separate reads produced a live node/zero-generation
            // pair across native1D01510's clear, and the reverse on publication.
            std::array<std::uint8_t,0x30> bytes{};
            if(!take(o.cinematic_manager+0x88,bytes))return false;
            std::memcpy(&p.node,bytes.data(),8);std::memcpy(&p.generation,bytes.data()+8,4);
            p.previous_alive=bytes[0x20];std::memcpy(&p.timestamp,bytes.data()+0x28,8);
            if(p.previous_alive<=1)return true;
            if(failure)*failure={expression_pose::OwnerFailureCode::unavailable,1,o.cinematic_manager+0xA8,p.previous_alive,0};
            return false;
        };
        const auto retain_live_scene=[&](const Publication &p,std::uintptr_t &node,std::uint32_t &scene_generation)
        {
            // 1D01510 clears the manager's published handle every update;
            // 1D08A60 republishes it later. A deferred facial worker can run
            // between them. Retain ONLY an already-owned scene while both
            // slot fields are empty and its original native lifetime/state
            // proof still passes. New/nonempty scenes and failed reads never
            // inherit this token. World clocks must remain strictly frozen.
            node=p.node;scene_generation=p.generation;
            if(node||scene_generation)return bool(node)&&bool(scene_generation);
            const auto reader=[](std::uintptr_t at,void *destination,std::size_t size)
            {
                SIZE_T copied=0;
                return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(at),
                    destination,size,&copied)&&copied==size;
            };
            const bool rebuilding=p.previous_alive&&p.timestamp==-0x4000000000000000LL;
            if(!owned_scene||!owned_scene_generation)
            {
                // A first observation inside the proved native rebuild gap
                // is unknown, not evidence that no cinematic exists. Do not
                // publish a selectable scene-zero owner that will immediately
                // change when the same update registers its active process.
                if(rebuilding&&failure)*failure={expression_pose::OwnerFailureCode::unavailable,
                    8,o.cinematic_manager+0x88,0,0};
                return !rebuilding;
            }
            if(rebuilding&&frozen_now()&&
               cinematic_state::detail::handle_active(reader,base_,owned_scene,owned_scene_generation)==true)
            {node=owned_scene;scene_generation=owned_scene_generation;}
            return true;
        };
        bool coherent=false;
        for(unsigned attempt=0;attempt<3;++attempt)
        {
            Publication first{},second{};
            std::uintptr_t node=0,confirmed_node=0,manager_again=0;
            std::uint32_t scene_generation=0,confirmed_generation=0;
            if(!publication(first))return false;
            const bool first_valid=retain_live_scene(first,node,scene_generation);
            if(!publication(second))return false;
            const bool second_valid=retain_live_scene(second,confirmed_node,confirmed_generation);
            if(!take(base_+0x6C66478,manager_again)||!same(base_+0x6C66478,manager_again,o.cinematic_manager))return false;
            if(first_valid&&second_valid&&node==confirmed_node&&scene_generation==confirmed_generation)
            {o.cinematic_node=node;o.cinematic_generation=scene_generation;coherent=true;break;}
            // Retry only a changing publication, never a stable malformed pair
            // or an observed different scene/generation. No delay or grace
            // period, and an owned empty-slot fallback still proves its native
            // process lifetime and actual frozen clocks on each observation.
            const auto compatible=[&](const Publication &p)
            {return !owned_scene||((!p.node||p.node==owned_scene)&&
                (!p.generation||p.generation==owned_scene_generation));};
            if(failure)*failure={expression_pose::OwnerFailureCode::unavailable,8,o.cinematic_manager+0x88,
                second.node,first.node};
            if(first==second&&!first.node&&first.generation&&!owned_scene&&failure)
                *failure={expression_pose::OwnerFailureCode::mismatch,4,o.cinematic_manager+0x90,first.generation,0};
            if(first==second||!compatible(first)||!compatible(second))return false;
        }
        if(!coherent)return false;
        if(failure)*failure={};
        return player_still_current();
    }

    bool owner_still_current() const
    {
        // Called under the shared lock. Pointer validation uses guarded reads,
        // including in the worker; an expired actor can only disable the pose.
        Owner current{};
        return read_owner(current,nullptr,owner_.cinematic_node,owner_.cinematic_generation) && current == owner_;
    }
    bool eligible_locked(int index)
    {
        if (!installed_.load(std::memory_order_acquire) || index < 0 || selected_.load() != index) return false;
        if (frozen_now() && owner_still_current()) return true;
        // A worker can observe a transient thaw/actor replacement between two
        // Photo updates. It permanently invalidates that selection, rather than
        // allowing the next frozen frame to silently resurrect it.
        int expected = index;
        if (selected_.compare_exchange_strong(expected, -1)) epoch_.fetch_add(1, std::memory_order_acq_rel);
        return false;
    }

    std::uint32_t interpret_native(std::uint32_t *commands, std::uint32_t words, void *context,
        std::uint32_t segment, void *arg5, void *arg6, void *arg7)
    {
        return performance_capture::measure(performance_capture::Site::body_native,[&]{
            return interpret_(commands,words,context,segment,arg5,arg6,arg7);
        });
    }

    static void produce_hook(CommandList *list, const void *context, std::uint32_t segment)
    {
        auto &r = *instance_;
        const auto initial_size = list->size;
        r.produce_(list, context, segment);
        if (initial_size || (segment != 0 && segment != 2)) return;
        // This context is owned by the still-active native caller and was just
        // dereferenced by the original producer. No extra memory query or lock
        // is needed to reject other actors or observe an unselected Chloe.
        const auto address = reinterpret_cast<std::uintptr_t>(context);
        const auto data = *reinterpret_cast<const std::uintptr_t *>(context);
        if (!data || data != r.observed_data_.load(std::memory_order_acquire)) return;
        const auto phase = *reinterpret_cast<const std::uint8_t *>(address + 0x10);
        r.observed_.fetch_add(1);
        r.last_phase_.store(phase);
        if (segment == 0) { r.observed_base_.fetch_add(1); r.base_phase_.store(phase); }
        else { r.observed_fingers_.fetch_add(1); r.finger_phase_.store(phase); }
        if (r.selected_.load(std::memory_order_acquire) < 0) return;
        AcquireSRWLockShared(&r.lock_);
        const int index = r.selected_.load(std::memory_order_acquire);
        std::uintptr_t skeleton = 0;
        if (data == r.owner_.data && read(address + 8, skeleton) && skeleton == r.owner_.skeleton)
        {
            // Phase2's later full-pose copy is handled at consumption, where
            // scratch lifetime and native cache preservation are well bounded.
            // The original producer has just written this native-owned list
            // and its arena, before dispatch can publish either to a worker.
            // Querying the entire containing virtual-memory region here can
            // walk a large arena despite our edit touching only a few words.
            // append_pose validates the full encoding and available capacity
            // before its first write; no pointer or allocation is retained.
            if ((phase == 1 || (phase == 2 && segment == 0)) && r.eligible_locked(index))
            {
                const auto result = append_pose(*list, *r.descriptor(index), r.epoch_.load(std::memory_order_acquire));
                r.last_edit_.store(result);
                if (result == EditResult::inserted) r.produced_.fetch_add(1);
            }
        }
        ReleaseSRWLockShared(&r.lock_);
    }

    static std::uint32_t interpret_hook(std::uint32_t *commands, std::uint32_t words, void *context,
                                       std::uint32_t segment, void *arg5, void *arg6, void *arg7)
    {
        performance_capture::Scope timing(performance_capture::Site::body_consumer);
        auto &r = *instance_;
        auto original_body = [&] { return interpret_body(commands, words, context, segment, arg5, arg6, arg7); };
        auto body = [&] {return r.with_game_capture(context,segment,commands,words,original_body);};
        // Native empty lists return before touching their context. Preserve
        // that contract even when a gaze session is enabled.
        if (!words) return body();
        auto consume = [&] { return r.expressions_ ? r.expressions_->invoke_consumer(context, segment, body, commands, words) : body(); };
        // The gaze adapter rejects foreign native contexts before locking. Its
        // gate spans the complete consumer, including lists with no body pose.
        return r.gaze_ ? r.gaze_->invoke_consumer(context, segment, consume) : consume();
    }

    static std::uint32_t interpret_body(std::uint32_t *commands, std::uint32_t words, void *context,
                                       std::uint32_t segment, void *arg5, void *arg6, void *arg7)
    {
        auto &r = *instance_;
        // Native input words are valid for the duration of this original call.
        // Foreign lists take the direct path even after a former pose is released.
        if (words < 2 || commands[0] != 0x00020000 || commands[1] != command_marker)
            return r.interpret_native(commands, words, context, segment, arg5, arg6, arg7);
        struct Custom { std::uint32_t offset; int index; std::uint32_t epoch; };
        std::array<Custom, 8> custom{};
        std::size_t count = 0;
        // Only this adapter's native heap commands are mutable. Joint-buffer
        // pointer identity distinguishes our commands from all native poses.
        // The native caller owns these commands through interpreter return.
        // Only our producer can mark the mutable native arena above; exact
        // joint-pointer identity below then identifies each inserted record.
        // Preserve bounded parsing, epoch/owner/mask checks and the complete
        // consumer barrier, without rescanning the arena's memory mapping.
        if (words <= 4096)
        {
            for (std::uint32_t offset = 0; offset < words;)
            {
                const auto header = commands[offset];
                const auto length = header >> 16;
                if (length < 2 || length > words - offset) break;
                if (header == 0x000A000A)
                {
                    const JointParams *joints = nullptr;
                    std::memcpy(&joints, commands + offset + 4, sizeof(joints));
                    if(joints==native_body::source.joints&&count<custom.size())
                        custom[count++]={offset,native_body::pose_index,commands[offset+3]};
                    for (std::size_t index = 0; index < r.count_; ++index)
                        if (joints == r.poses_[index].descriptor->joints && count < custom.size())
                        { custom[count++] = {offset, static_cast<int>(index), commands[offset + 3]}; break; }
                }
                offset += length;
            }
        }
        if (!count) return r.interpret_native(commands, words, context, segment, arg5, arg6, arg7);
        performance_capture::measure(performance_capture::Site::body_gate,[&]{AcquireSRWLockShared(&r.lock_);});
        bool applied = false;
        std::uint8_t native_flags = 1;
        const bool native_skip = !read(reinterpret_cast<std::uintptr_t>(context) + 0x20, native_flags) || (native_flags & 1);
        if (native_skip) r.native_skipped_.fetch_add(1);
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto &entry = custom[index];
            const auto *descriptor = r.descriptor(entry.index);
            const float *controls = nullptr;
            const std::uint8_t *masks = nullptr;
            std::memcpy(&controls, commands + entry.offset + 6, sizeof(controls));
            std::memcpy(&masks, commands + entry.offset + 8, sizeof(masks));
            if (native_skip || entry.epoch != r.epoch_.load(std::memory_order_acquire) || !r.eligible_locked(entry.index) ||
                controls != descriptor->controls || masks != descriptor->valid_bits)
            {
                const auto *empty = empty_masks_.data();
                std::memcpy(commands + entry.offset + 8, &empty, sizeof(empty));
                r.suppressed_.fetch_add(1);
            }
            else applied = true;
        }
        EditableScope edit_scope{};
        if (applied && count == 1)
        {
            edit_scope.original = r.descriptor(custom[0].index);
            edit_scope.effective = r.editor_.effective_descriptor({r.epoch_.load(), custom[0].index});
            if (!edit_scope.effective) edit_scope.effective = edit_scope.original;
        }
        auto *previous_edit = active_edit_;
        active_edit_ = edit_scope.original ? &edit_scope : nullptr;
        // This lock deliberately spans the COMPLETE native interpreter. Locking
        // only EvaluatePose would permit release between its copy and Blend.
        auto consume_base=[&] { return r.interpret_base(commands, words, context, segment, arg5, arg6, arg7, custom[0].offset, custom[0].index); };
        const auto returned = applied && segment == 0 && count == 1
            ? (r.cloth_ ? r.cloth_->invoke_body_consumer(r.owner_.data,r.epoch_.load(std::memory_order_acquire),custom[0].index,consume_base) : consume_base())
            : r.interpret_native(commands, words, context, segment, arg5, arg6, arg7);
        if (applied && segment != 0){r.evaluated_.fetch_add(1);r.note_user_pose_segment(segment);}
        active_edit_ = previous_edit;
        ReleaseSRWLockShared(&r.lock_);
        return returned;
    }

    // Kept out of the common wrapper so its bounded scratch is allocated only
    // for a selected base-segment invocation, never for all game characters.
    __attribute__((noinline)) std::uint32_t interpret_base(std::uint32_t *commands, std::uint32_t words, void *context,
        std::uint32_t segment, void *arg5, void *arg6, void *arg7, std::uint32_t custom_offset, int index)
    {
        performance_capture::Scope timing(performance_capture::Site::body_base);
        std::uint32_t *full_source_field = nullptr;
        const JointParams *original_source = nullptr;
        std::uintptr_t output = 0, cache = 0;
        bool valid = read(owner_.data + 0x100, cache) &&
            writable(cache, base_joint_count * sizeof(JointParams));
        for (std::uint32_t offset = 0; valid && offset < words; offset += commands[offset] >> 16)
        {
            if (commands[offset] == 0x0006000E)
            {
                if (full_source_field) { valid = false; break; }
                full_source_field = commands + offset + 2;
                std::memcpy(&original_source, full_source_field, sizeof(original_source));
                valid = reinterpret_cast<std::uintptr_t>(original_source) == cache;
            }
            else if (commands[offset] == 0x0006001B)
            {
                std::uintptr_t destination = 0;
                std::memcpy(&destination, commands + offset + 2, sizeof(destination));
                if (output || destination != cache || commands[offset + 4] != 0 || commands[offset + 5] != base_joint_count)
                { valid = false; break; }
                output = destination;
            }
        }
        // With no cache export and no cached input, phase1 cannot feed back.
        if (valid && !output && !full_source_field && !cloth_)
        {
            const auto returned = interpret_native(commands, words, context, segment, arg5, arg6, arg7);
            evaluated_.fetch_add(1);
            note_user_pose_segment(0);
            return returned;
        }
        BaseCachePlan plan;
        auto reader = [](std::uintptr_t address, auto &value) { return read(address, value); };
        const auto *effective = active_edit_ ? active_edit_->effective : descriptor(index);
        valid = valid && plan.prepare(cache, owner_.hierarchy, *effective, full_source_field != nullptr, reader);
        if (!valid)
        {
            const auto *empty = empty_masks_.data();
            std::memcpy(commands + custom_offset + 8, &empty, sizeof(empty));
            suppressed_.fetch_add(1);
            selected_.store(-1);
            epoch_.fetch_add(1);
            return interpret_native(commands, words, context, segment, arg5, arg6, arg7);
        }
        if (full_source_field)
        {
            const auto *merged = plan.merged.data();
            std::memcpy(full_source_field, &merged, sizeof(merged));
        }
        auto *previous = active_cache_plan_;
        active_cache_plan_ = &plan;
        const auto returned = interpret_native(commands, words, context, segment, arg5, arg6, arg7);
        active_cache_plan_ = previous;
        if (full_source_field) std::memcpy(full_source_field, &original_source, sizeof(original_source));
        std::uintptr_t confirmed = 0;
        if (output && plan.captured && owner_still_current() && read(owner_.data + 0x100, confirmed) && confirmed == cache &&
            writable(cache, base_joint_count * sizeof(JointParams)))
        {
            plan.restore_owned_inputs();
            restored_.fetch_add(1);
        }
        if (plan.captured)
        {
            evaluated_.fetch_add(1);
            note_user_pose_segment(0);
            if (plan.phase2) cached_phase_.fetch_add(1);
        }
        return returned;
    }

    static void *evaluate_hook(void *result, void *stack, std::uint32_t slot, const JointParams *joints,
                               const float *controls, const std::uint8_t *masks)
    {
        auto &r = *instance_;
        const auto *edit = active_edit_;
        if (edit && slot == 1 && joints == edit->original->joints &&
            masks == edit->original->valid_bits && controls == edit->original->controls)
        { joints = edit->effective->joints; masks = edit->effective->valid_bits; }
        auto *plan = active_cache_plan_;
        if (plan && !plan->phase2 && slot == 1 && joints == plan->pose->joints && masks == plan->pose->valid_bits)
        {
            auto reader = [](std::uintptr_t address, auto &value) { return read(address, value); };
            if (!plan->capture_phase1(reinterpret_cast<std::uintptr_t>(stack), reader))
            {
                masks = empty_masks_.data();
                r.suppressed_.fetch_add(1);
                r.selected_.store(-1);
                r.epoch_.fetch_add(1);
            }
        }
        const auto returned=r.evaluate_(result, stack, slot, joints, controls, masks);
        const int selected=r.selected_.load(std::memory_order_acquire);
        if(r.cloth_ && slot==1 && r.valid_index(selected) &&
            joints==(edit ? edit->effective : r.descriptor(selected))->joints && masks==(edit ? edit->effective : r.descriptor(selected))->valid_bits &&
            (!plan || plan->captured)) r.cloth_->mark_body_applied(plan ? &plan->native[44] : nullptr);
        return returned;
    }

    static bool valid_library(const PoseView *poses, std::size_t count)
    {
        // Library edits are supported; the current 50-item product selection is
        // a generator/provenance constraint, not a runtime hard-coded count.
        if (!poses || !count || count > 4096) return false;
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto &view = poses[index];
            const auto *p = view.descriptor;
            if (!view.label || !*view.label || !p || p->hierarchy_id != hierarchy_id || p->reserved ||
                !p->valid_bits || !p->joints || !p->controls ||
                (reinterpret_cast<std::uintptr_t>(p->joints) & 15) ||
                (reinterpret_cast<std::uintptr_t>(p->valid_bits) & 15) ||
                (reinterpret_cast<std::uintptr_t>(p->controls) & 15)) return false;
            for (std::size_t other = 0; other < index; ++other)
                if (poses[other].descriptor->joints == p->joints) return false;
            for (std::size_t joint = 0; joint < joint_count; ++joint)
                for (float value : p->joints[joint].values)
                    if (!std::isfinite(value) || std::abs(value) > 100000.0f) return false;
            for (std::size_t control = 0; control < control_count; ++control)
                if (!std::isfinite(p->controls[control])) return false;
            bool any = false;
            for (std::size_t byte = 0; byte < validity_bytes; ++byte)
            {
                if (p->valid_bits[byte] & static_cast<std::uint8_t>(~allowed_body_mask[byte])) return false;
                any = any || p->valid_bits[byte];
            }
            if (!any) return false;
        }
        return true;
    }
    bool fail(const char *reason) { error_ = reason; return false; }

    inline static Runtime *instance_ = nullptr;
    struct EditableScope { const PoseDescriptor *original = nullptr, *effective = nullptr; };
    inline static thread_local EditableScope *active_edit_ = nullptr;
    inline static thread_local BaseCachePlan *active_cache_plan_ = nullptr;
    alignas(16) inline static const std::array<std::uint8_t, validity_bytes> empty_masks_{};
    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    Producer produce_ = nullptr;
    Interpreter interpret_ = nullptr;
    Evaluator evaluate_ = nullptr;
    eye_gaze::Runtime *gaze_ = nullptr;
    expression_pose::Runtime *expressions_ = nullptr;
    cloth_pose::Runtime *cloth_ = nullptr;
    std::uintptr_t base_ = 0;
    const PoseView *poses_ = nullptr;
    std::size_t count_ = 0;
    Owner owner_{}, observed_owner_{};
    pose_editor::Workspace editor_;
    native_body::Capture game_capture_;
    void note_user_pose_segment(unsigned segment)
    {
        performance_capture::Scope timing(performance_capture::Site::pose_history);
        // Caller holds the complete native interpreter's shared barrier. A
        // queue/import acknowledgment alone is never a rendered-pose receipt.
        if(segment<8&&user_pose_state_.load()==UserPoseState::applied)
            user_pose_segments_.fetch_or(1u<<segment,std::memory_order_release);
        // This is reached only after a validated interpreter consumed the pose.
        // A selected-but-rejected command therefore never becomes pose_applied.
        // Distinct segments share one application identity; only the first
        // carries the complete lossless record, avoiding per-frame log spam.
        if(!diagnostic_history::recorder.enabled()||segment>=8)return;
        try
        {
            const auto state=editor_.status_snapshot();
            if(state.dragging)return;
            std::lock_guard history_lock(history_gate_);
            const std::array<std::uint64_t,3> key{epoch_.load(),history_selection_,state.available?state.revision:0};
            if(key!=history_applied_key_){history_applied_key_=key;history_segments_=0;}
            if(history_segments_&(1u<<segment))return;
            const bool first=history_segments_==0;history_segments_|=1u<<segment;
            diagnostic_history::record(first?"pose_applied":"pose_segment_applied",[&]
            {
                auto fields=history_identity()+",\"revision\":"+std::to_string(key[2])+
                    ",\"segment\":"+std::to_string(segment)+",\"action\":"+diagnostic_history::quote(history_action_)+
                    ",\"undo_depth\":"+std::to_string(state.undo_depth);
                pose_editor::Record record;
                if(first&&state.available&&editor_.export_record(state.token(),history_label(),history_custom_,record))
                    fields+=","+diagnostic_history::pose_fields(record);
                return fields;
            });
        }
        catch(...){diagnostic_history::recorder.failure();}
    }
    std::string_view history_label()const
    {
        if(!history_name_.empty())return history_name_;
        const auto selection=selected_.load();
        return selection==native_body::pose_index?"Captured game or cutscene pose":
            valid_index(selection)?poses_[selection].label:"Game pose";
    }
    void history_commit()const noexcept
    {
        diagnostic_history::record("pose_edit_committed",[&]
        {
            const auto state=editor_.status_snapshot();pose_editor::Record record;
            auto fields=history_identity()+",\"action\":"+diagnostic_history::quote(history_action_)+
                ",\"revision\":"+std::to_string(state.revision)+",\"undo_depth\":"+std::to_string(state.undo_depth);
            if(state.available&&!state.dragging&&editor_.export_record(state.token(),history_label(),history_custom_,record))
                fields+=","+diagnostic_history::pose_fields(record);
            return fields;
        });
    }
    std::string history_identity()const
    {
        return "\"epoch\":"+std::to_string(epoch_.load())+",\"selection_id\":"+std::to_string(history_selection_)+
            ",\"index\":"+std::to_string(selected_.load())+",\"label\":"+diagnostic_history::quote(history_label());
    }
    void history_release(const char *reason)const noexcept
    {
        if(selected_.load()>=0)diagnostic_history::record("pose_released",[&]
            {return history_identity()+",\"reason\":"+diagnostic_history::quote(reason);});
    }
    std::uint64_t history_selection_=0;std::string history_name_;bool history_custom_=false;
    const char *history_action_="manual_edit";
    std::mutex history_gate_;std::array<std::uint64_t,3> history_applied_key_{};unsigned history_segments_=0;
    std::atomic<UserPoseState> user_pose_state_{UserPoseState::none};
    std::uint64_t user_pose_serial_=0,user_pose_revision_=0,pending_user_deadline_=0;
    std::atomic<unsigned> user_pose_segments_{0};
    pose_editor::DragToken editor_drag_{};
    pose_editor::DragToken scale_drag_{};
    std::mutex motion_mutex_;
    std::atomic<bool> motion_enabled_{false};
    std::atomic<int> motion_intensity_{100};
    std::atomic<bool> motion_aiming_{false};
    std::atomic<std::uint64_t> motion_frame_{1};
    chloe::CharacterMotion motion_;
    retained_breast_scale::Runtime retained_scale_;
    const std::string_view *editor_source_ids_ = nullptr;
    std::size_t editor_source_count_ = 0;
    std::optional<pose_editor::Record> pending_user_pose_;
    std::atomic<bool> installed_{false}, frozen_{false};
    std::atomic<int> selected_{-1};
    std::atomic<std::uint32_t> epoch_{1};
    std::atomic<std::uint64_t> pending_{0};
    std::atomic<std::uint64_t> produced_{0}, evaluated_{0}, suppressed_{0};
    std::atomic<std::uint64_t> observed_{0};
    std::atomic<std::uintptr_t> observed_data_{0};
    std::atomic<std::uint64_t> native_skipped_{0}, restored_{0}, cached_phase_{0};
    std::atomic<std::uint64_t> observed_base_{0}, observed_fingers_{0};
    std::atomic<std::uint32_t> base_phase_{0}, finger_phase_{0};
    std::atomic<std::uint32_t> last_phase_{0};
    std::atomic<EditResult> last_edit_{EditResult::no_group};
    bool attempted_ = false;
    const char *error_ = "Body pose is not installed.";
};
}
