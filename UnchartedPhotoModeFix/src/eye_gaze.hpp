#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>
#include <atomic>
#include <limits>
#include <utility>
#include "eye_gaze_math.hpp"
#include "native_photo_freeze.hpp"

namespace eye_gaze
{
struct OwnerIdentity
{
    std::uintptr_t data = 0, skeleton = 0, hierarchy = 0;
    std::uint32_t player_generation = 0;
    std::uintptr_t cinematic_node = 0;
    std::uint32_t cinematic_generation = 0;
    bool operator==(const OwnerIdentity &) const = default;
};

// One pinned owner. The body interpreter's outer wrapper supplies the complete
// consumer boundary, including unmarked native lists with no body pose selected.
// Lock ordering is gaze gate -> body gate. Photo synchronization must call this
// component AFTER dropping the body gate. Neither component calls the engine.
class Runtime
{
public:
    using Evaluator = void *(*)(void *result, void *processing);
    // Optional shared observer for the frozen attachment component. It may
    // copy solved hierarchy data; it must not retain stack pointers, call the
    // engine, throw, or acquire locks in the reverse consumer order.
    using HierarchyObserver = void (*)(void *result, void *processing);
    // Optional child attachment scratch adapter. It must invoke the supplied
    // native evaluator exactly once, restore its input pointer before return,
    // and preserve the same synchronous lifetime/lock rules as the observer.
    using HierarchyInvoker = void *(*)(void *result, void *processing, Evaluator original);
    struct Snapshot
    {
        bool installed = false, frozen = false, enabled = false, captured = false;
        std::uint32_t epoch = 0;
        std::uint64_t applied = 0, rejected = 0, consumers = 0, rebased = 0;
        Status last_status = Status::idle;
    };
    Runtime() = default;
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    bool install(std::uintptr_t base, std::size_t image_size, HierarchyObserver observer = nullptr,
                 HierarchyInvoker invoker = nullptr)
    {
        if (attempted_) return installed_.load(std::memory_order_acquire) && base == base_ &&
                               observer == observer_ && invoker == invoker_;
        attempted_ = true;
        if (instance_ || !base || image_size < 0x3FE1090 || base > std::numeric_limits<std::uintptr_t>::max()-image_size)
            return fail("Eye gaze image identity or address range did not validate.");
        constexpr std::array<std::uint8_t,16> expected{
            0x4C,0x8B,0xDC,0x41,0x54,0x41,0x55,0x41,0x56,0x48,0x81,0xEC,0x90,0,0,0};
        std::array<std::uint8_t,16> actual{};
        if (!accessible(base+evaluator_rva,expected.size(),true) || !read(base+evaluator_rva,actual) || actual != expected)
            return fail("Eye gaze hierarchy evaluator signature did not validate; no hook changed.");
        const auto initialized = MH_Initialize();
        if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED)
            return fail("Eye gaze could not initialize the existing hook library.");
        auto *target = reinterpret_cast<void *>(base+evaluator_rva);
        if (MH_CreateHook(target,reinterpret_cast<void *>(&evaluate_hook),reinterpret_cast<void **>(&evaluate_)) != MH_OK)
            return fail("Eye gaze hierarchy hook preparation failed.");
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&evaluate_hook),&pinned))
        {
            MH_RemoveHook(target);
            return fail("Eye gaze could not pin its module; no hook enabled.");
        }
        base_ = base;
        observer_ = observer;
        invoker_ = invoker;
        instance_ = this;
        if (MH_EnableHook(target) != MH_OK)
        {
            MH_RemoveHook(target);
            instance_ = nullptr;
            evaluate_ = nullptr;
            observer_ = nullptr;
            invoker_ = nullptr;
            return fail("Eye gaze hook activation failed; tracking remains disabled.");
        }
        installed_.store(true,std::memory_order_release);
        error_ = nullptr;
        return true;
    }

    bool request(bool enabled, std::uint32_t observed_epoch)
    {
        if (!installed_.load(std::memory_order_acquire) || !frozen_.load(std::memory_order_acquire) ||
            observed_epoch == std::numeric_limits<std::uint32_t>::max() || observed_epoch != epoch_.load(std::memory_order_acquire))
            return false;
        pending_.store((std::uint64_t{observed_epoch}<<32)|(enabled ? 1u : 2u),std::memory_order_release);
        return observed_epoch == epoch_.load(std::memory_order_acquire);
    }
    void request_reset() { static_cast<void>(request(false,epoch_.load(std::memory_order_acquire))); }

    void publish_camera(Vec3 position)
    {publish_targets({position,position});}
    void publish_targets(const Targets &positions)
    {
        AcquireSRWLockExclusive(&state_lock_);
        camera_ = positions.left;right_camera_=positions.right;
        camera_valid_ = finite(positions.left)&&finite(positions.right);
        ReleaseSRWLockExclusive(&state_lock_);
    }

    // publication_allowed must be nonblocking and must not acquire another
    // consumer gate. The native Photo host checks its current callback scope.
    void synchronize(bool frozen, const OwnerIdentity &current, bool (*publication_allowed)())
    {
        if (!installed_.load(std::memory_order_acquire)) return;
        const bool eligible = frozen && current.data >= 0x10000 && current.skeleton >= 0x10000 &&
            current.hierarchy >= 0x10000 && current.player_generation &&
            current.data <= std::numeric_limits<std::uintptr_t>::max()-0x200;
        AcquireSRWLockExclusive(&gate_);
        if (publication_allowed && !publication_allowed())
        { ReleaseSRWLockExclusive(&gate_); return; }
        const auto pending = pending_.exchange(0,std::memory_order_acq_rel);
        const bool changed = current != owner_;
        if (!eligible || changed)
        {
            if (frozen_.load() || enabled_.load() || changed) advance_epoch();
            enabled_.store(false,std::memory_order_release);
            clear_capture();
        }
        owner_ = eligible ? current : OwnerIdentity{};
        expected_skeleton_.store(owner_.skeleton,std::memory_order_release);
        expected_root_.store(owner_.data ? owner_.data+0x1C0 : 0,std::memory_order_release);
        frozen_.store(eligible,std::memory_order_release);
        if (eligible && !changed && static_cast<std::uint32_t>(pending>>32) == epoch_.load(std::memory_order_acquire))
        {
            const auto intent = static_cast<std::uint32_t>(pending);
            if (intent == 1 || intent == 2)
            {
                if (intent == 2 || !enabled_.load()) clear_capture();
                enabled_.store(intent == 1,std::memory_order_release);
            }
        }
        ReleaseSRWLockExclusive(&gate_);
    }

    // Called synchronously before Space resumes native clocks or Photo exits.
    // This waits for all hierarchy, world and skinning output in an accepted
    // consumer. No native eye input was modified and no restoration write is
    // needed. A later pause requires a new explicit request.
    void release()
    {
        AcquireSRWLockExclusive(&gate_);
        advance_epoch();
        pending_.store(0,std::memory_order_release);
        enabled_.store(false,std::memory_order_release);
        frozen_.store(false,std::memory_order_release);
        owner_ = {};
        expected_skeleton_.store(0,std::memory_order_release);
        expected_root_.store(0,std::memory_order_release);
        clear_capture();
        ReleaseSRWLockExclusive(&gate_);
    }

    template<class Consumer>
    std::uint32_t invoke_consumer(const void *context, std::uint32_t segment, Consumer &&consume)
    {
        // The original native interpreter requires a valid context. Foreign
        // actors and disabled tracking pay only these bounded identity checks.
        if (!enabled_.load(std::memory_order_acquire) || segment != 0 || !context)
            return std::forward<Consumer>(consume)();
        std::uintptr_t skeleton = 0, root = 0;
        std::memcpy(&skeleton,context,sizeof(skeleton));
        std::memcpy(&root,static_cast<const std::uint8_t *>(context)+0x10,sizeof(root));
        if (skeleton != expected_skeleton_.load(std::memory_order_acquire) || root != expected_root_.load(std::memory_order_acquire))
            return std::forward<Consumer>(consume)();
        // Nested native evaluation inherits the outer complete-consumer gate;
        // the hook still validates its own hierarchy/root/segment identity.
        if (active_scope_) return std::forward<Consumer>(consume)();
        SharedGuard guard(gate_);
        if (!enabled_.load(std::memory_order_acquire) || !frozen_.load(std::memory_order_acquire) ||
            owner_.skeleton != skeleton || owner_.data+0x1C0 != root)
            return std::forward<Consumer>(consume)();
        if (!frozen_now())
        {
            enabled_.store(false,std::memory_order_release);
            frozen_.store(false,std::memory_order_release);
            advance_epoch();
            last_status_.store(Status::native_thawed,std::memory_order_release);
            return std::forward<Consumer>(consume)();
        }
        Scope scope{this,owner_,reinterpret_cast<std::uintptr_t>(context),{}};
        AcquireSRWLockShared(&state_lock_);
        const bool camera_valid = camera_valid_;
        scope.cameras = {camera_,right_camera_};
        ReleaseSRWLockShared(&state_lock_);
        if (!camera_valid) return std::forward<Consumer>(consume)();
        Scope *previous = active_scope_;
        active_scope_ = &scope;
        struct RestoreScope { Scope *previous; ~RestoreScope() { active_scope_ = previous; } } restore{previous};
        consumers_.fetch_add(1,std::memory_order_relaxed);
        return std::forward<Consumer>(consume)();
    }

    Snapshot snapshot() const
    {
        return {installed_.load(),frozen_.load(),enabled_.load(),captured_.load(),epoch_.load(),
                applied_.load(),rejected_.load(),consumers_.load(),rebased_.load(),last_status_.load()};
    }
    bool installed() const { return installed_.load(std::memory_order_acquire); }
    const char *error() const { return error_; }

private:
    friend struct PublicationTestAccess;
    struct SharedGuard
    {
        SRWLOCK &lock;
        explicit SharedGuard(SRWLOCK &value) : lock(value) { AcquireSRWLockShared(&lock); }
        ~SharedGuard() { ReleaseSRWLockShared(&lock); }
    };
    struct Scope { Runtime *runtime; OwnerIdentity owner; std::uintptr_t context; Targets cameras; };
    static constexpr std::uintptr_t evaluator_rva = 0x217B630;

    template<class T> static bool read(std::uintptr_t address, T &value)
    {
        SIZE_T copied = 0;
        return address >= 0x10000 && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(address),
               &value,sizeof(value),&copied) && copied == sizeof(value);
    }
    static bool accessible(std::uintptr_t address, std::size_t size, bool executable = false)
    {
        MEMORY_BASIC_INFORMATION memory{};
        if (!address || VirtualQuery(reinterpret_cast<const void *>(address),&memory,sizeof(memory)) != sizeof(memory) ||
            memory.State != MEM_COMMIT || (memory.Protect&(PAGE_GUARD|PAGE_NOACCESS))) return false;
        const auto protection = memory.Protect&0xFF;
        if (executable && protection != PAGE_EXECUTE_READ && protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY)
            return false;
        const auto start = reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
        return address >= start && address-start <= memory.RegionSize && size <= memory.RegionSize-(address-start);
    }
    bool frozen_now() const
    {
        return native_photo::strictly_frozen(base_);
    }
    void advance_epoch()
    {
        auto value = epoch_.load(std::memory_order_acquire);
        while (value != std::numeric_limits<std::uint32_t>::max() &&
               !epoch_.compare_exchange_weak(value,value+1,std::memory_order_acq_rel)) {}
    }
    void clear_capture()
    {
        AcquireSRWLockExclusive(&state_lock_);
        original_eyes_ = {};
        captured_.store(false,std::memory_order_release);
        ReleaseSRWLockExclusive(&state_lock_);
    }
    void capture_native(std::span<const body_pose::JointParams> joints)
    {
        std::array<Quat,2> current{};
        for (std::size_t eye = 0; eye < eye_inputs.size(); ++eye)
            std::memcpy(&current[eye],joints[eye_inputs[eye]].values+4,sizeof(Quat));
        AcquireSRWLockExclusive(&state_lock_);
        // Capture the selected whole-expression baseline when its outer private
        // stage is active, otherwise native animation. Neither contains our
        // gaze, so switching/removing a preset rebases without gaze feedback.
        if (captured_.load(std::memory_order_acquire) && std::memcmp(current.data(),original_eyes_.data(),sizeof(current)))
            rebased_.fetch_add(1,std::memory_order_relaxed);
        original_eyes_ = current;
        captured_.store(true,std::memory_order_release);
        ReleaseSRWLockExclusive(&state_lock_);
    }

    static void *evaluate_hook(void *result, void *processing)
    {
        auto &runtime = *instance_;
        // Authored expression input must reach gaze before look_at/capture_native.
        // This makes explicit gaze the last eye rotation owner, while removing
        // gaze reveals the selected expression rather than a frozen cutscene eye.
        void *returned = runtime.invoker_ ? runtime.invoker_(result,processing,&evaluate_gaze_stage) :
            evaluate_gaze_stage(result,processing);
        // evaluate_scoped's restore guard has already put back input+50. The
        // observer sees solved native output+58 on every segment, even while
        // gaze is disabled, without installing a competing hierarchy hook.
        if (runtime.observer_) runtime.observer_(returned,processing);
        return returned;
    }
    static void *evaluate_gaze_stage(void *result, void *processing)
    {
        auto &runtime = *instance_;
        auto *scope = active_scope_;
        return !scope || scope->runtime != &runtime ? runtime.evaluate_(result,processing) :
            runtime.evaluate_scoped(result,processing,*scope);
    }
    // Keep the full named-node workspace out of every foreign hierarchy call.
    __declspec(noinline) void *evaluate_scoped(void *result, void *processing, const Scope &scope)
    {
        const auto address = reinterpret_cast<std::uintptr_t>(processing);
        std::uintptr_t hierarchy = 0, segment = 0, root = 0, input = 0, native_context = 0;
        std::uint32_t segment_offset = 0;
        std::array<std::uint8_t,32> segment_data{};
        Matrix object_root{};
        // The native procedural programs WRITE generated joints past the89
        // direct animation inputs. A short copy overwrites the caller's stack.
        alignas(16) std::array<body_pose::JointParams,base_named_joint_count> scratch{};
        if (!read(address+0x28,hierarchy) || hierarchy != scope.owner.hierarchy ||
            !read(address+0x08,native_context) || native_context != scope.context ||
            !read(native_context+0x10,root) || root != scope.owner.data+0x1C0 ||
            !read(address+0x38,segment) || !read(hierarchy+0x2C,segment_offset) ||
            segment_offset < 64 || segment_offset > 65536 || segment != hierarchy+segment_offset ||
            !read(segment,segment_data) || segment_data[0] || segment_data[1] ||
            segment_data[0x10] != 205 || segment_data[0x11] || segment_data[0x12] != 89 || segment_data[0x13] ||
            !read(address+0x50,input) || !read(input,scratch) || !read(root,object_root))
        {
            rejected_.fetch_add(1,std::memory_order_relaxed);
            last_status_.store(Status::context_mismatch,std::memory_order_release);
            return evaluate_(result,processing);
        }
        capture_native(scratch);
        const Status status = look_at_targets(scratch,object_root,scope.cameras);
        last_status_.store(status,std::memory_order_release);
        if (status != Status::applied && status != Status::clamped)
        {
            rejected_.fetch_add(1,std::memory_order_relaxed);
            return evaluate_(result,processing);
        }
        // This is a live native stack context under the complete interpreter
        // boundary. Swap its input pointer, never any persistent JointParams.
        // Native217B630 consumes synchronously; subsequent exports see the
        // exact original pointer and unmodified expression/input-cache bytes.
        auto **field = reinterpret_cast<const body_pose::JointParams **>(address+0x50);
        const body_pose::JointParams *original = *field;
        *field = scratch.data();
        struct RestoreInput
        {
            const body_pose::JointParams **field;
            const body_pose::JointParams *original;
            ~RestoreInput() { *field = original; }
        } restore{field,original};
        applied_.fetch_add(1,std::memory_order_relaxed);
        void *returned = evaluate_(result,processing);
        // Native hierarchy programs expand the direct89 records into205 named
        // records. Keep their generated tail for later native consumers, while
        // preserving the original direct inputs (including expression eyes).
        std::memcpy(const_cast<body_pose::JointParams *>(original)+base_joint_count,
                    scratch.data()+base_joint_count,
                    (base_named_joint_count-base_joint_count)*sizeof(body_pose::JointParams));
        return returned;
    }
    bool fail(const char *reason) { error_ = reason; return false; }

    inline static Runtime *instance_ = nullptr;
    inline static thread_local Scope *active_scope_ = nullptr;
    SRWLOCK gate_ = SRWLOCK_INIT, state_lock_ = SRWLOCK_INIT;
    Evaluator evaluate_ = nullptr;
    HierarchyObserver observer_ = nullptr;
    HierarchyInvoker invoker_ = nullptr;
    std::uintptr_t base_ = 0;
    OwnerIdentity owner_{};
    Vec3 camera_{};
    Vec3 right_camera_{};
    bool camera_valid_ = false, attempted_ = false;
    std::array<Quat,2> original_eyes_{};
    std::atomic<bool> installed_{false}, frozen_{false}, enabled_{false}, captured_{false};
    std::atomic<std::uintptr_t> expected_skeleton_{0}, expected_root_{0};
    std::atomic<std::uint32_t> epoch_{1};
    std::atomic<std::uint64_t> pending_{0}, applied_{0}, rejected_{0}, consumers_{0}, rebased_{0};
    std::atomic<Status> last_status_{Status::idle};
    const char *error_ = "Eye gaze is not installed.";
};
}
