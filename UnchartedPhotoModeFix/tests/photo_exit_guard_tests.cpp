#include "../src/photo_exit_guard.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>

static std::atomic<unsigned> checks{0};
static void require(bool value, const char *message)
{
    ++checks;
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

using NativeExit = void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t);
static std::array<std::uintptr_t, 4> observed_args{};
static std::atomic<unsigned> callback_calls{0}, original_calls{0}, sequence{0};
static std::atomic<bool> block_callback{false}, callback_entered{false}, allow_callback{false};
static unsigned native_active = 1, native_pauses = 2;
static std::uint8_t *fixture_image=nullptr;
static bool exit_ready=true,last_normal=false;
static bool expected_authorization=true;
static unsigned prepare_calls=0,after_calls=0,commit_calls=0;
static bool commit_ready=true,audio_active=false,revoke_in_release=false,revoke_after_activation=false;
static std::future<void> competing_fence;
static std::atomic<bool> allow_fence_end{false};

static void revoke_scope(bool wait_here)
{
    const auto generation=native_photo_callback::detail::generation.load();
    allow_fence_end=false;
    competing_fence=std::async(std::launch::async,[]
    {
        native_photo_callback::ExitFence fence;
        while(!allow_fence_end.load())SwitchToThread();
    });
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(native_photo_callback::detail::generation.load()==generation&&std::chrono::steady_clock::now()<deadline)
        SwitchToThread();
    require(native_photo_callback::detail::generation.load()!=generation,"competing forced fence revokes callback before draining actions");
    if(wait_here){allow_fence_end=true;competing_fence.get();}
}

static bool prepare_exit(bool normal)
{
    require(native_photo_callback::authorized()==expected_authorization,"exit preparation has only its callback authorization");
    require(sequence==0 && native_active==1 && native_pauses==2,"readiness precedes release and native writes");
    require(!audio_active,"cancellable preparation does not activate audio");
    last_normal=normal;++prepare_calls;return exit_ready;
}
static bool commit_exit(bool normal)
{
    require(native_photo_callback::authorized(),"final commit has a fresh authorized action");
    require(sequence==2&&native_active==1&&native_pauses==2&&!audio_active,
            "audio commit follows release and still precedes native writes");
    require(normal==last_normal,"final commit retains native exit classification");
    ++commit_calls;
    if(!commit_ready)return false;
    audio_active=true;
    if(revoke_after_activation)revoke_scope(false);
    return true;
}
static void after_exit(bool normal)
{
    require(sequence==3 && native_active==0 && native_pauses==1,"post-exit cleanup follows native teardown");
    require(normal==last_normal,"exit classification remains consistent");
    ++after_calls;sequence=4;
}

static void before_exit()
{
    require(native_photo_callback::authorized()==expected_authorization,"preparation and release share callback authorization");
    require(native_active == 1 && native_pauses == 2, "callback precedes every native state write");
    require(!audio_active,"release barrier finishes before any audio activation");
    require(sequence.exchange(1) == 0, "callback runs first, once");
    callback_calls.fetch_add(1);
    if (block_callback.load())
    {
        callback_entered.store(true);
        while (!allow_callback.load()) SwitchToThread();
    }
    if(revoke_in_release)revoke_scope(true);
    sequence.store(2);
}

static void original_exit(std::uintptr_t rcx, std::uintptr_t rdx, std::uintptr_t r8, std::uintptr_t r9)
{
    require(!native_photo_callback::authorized(),"original teardown runs outside the adapter scope");
    require(sequence.load() == 2, "callback completed before original begins");
    if(competing_fence.valid())
    {
        allow_fence_end=true;
        require(competing_fence.wait_for(std::chrono::seconds(5))==std::future_status::ready,
                "final Action was dropped before original can wait on another native exit fence");
        competing_fence.get();
    }
    auto gate_probe=std::async(std::launch::async,[]
    {
        std::unique_lock action_gate(native_photo_callback::detail::native_gate,std::try_to_lock);
        std::unique_lock callback_gate(native_photo_callback::detail::gate,std::try_to_lock);
        return action_gate.owns_lock()&&callback_gate.owns_lock()&&
            native_photo_callback::detail::exits.load()!=0;
    });
    require(gate_probe.get(),"original native wait runs without either adapter mutex while the exit fence remains active");
    observed_args = {rcx, rdx, r8, r9};
    ++original_calls;
    native_active = 0;
    fixture_image[0x3EC258C]=0;
    --native_pauses;
    sequence.store(3);
}

static void reset_case()
{
    callback_calls = 0; original_calls = 0; sequence = 0;
    callback_entered = false; allow_callback = false;
    native_active = 1; native_pauses = 2;
    observed_args = {};
    fixture_image[0x3EC258C]=1;
    prepare_calls=after_calls=commit_calls=0;exit_ready=commit_ready=true;last_normal=false;expected_authorization=true;
    audio_active=revoke_in_release=revoke_after_activation=false;
}

int main()
{
    constexpr std::size_t image_size = 0x3ED0000;
    constexpr std::size_t target_rva = 0xC1A550;
    auto *image = static_cast<std::uint8_t *>(VirtualAlloc(nullptr, image_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    require(image != nullptr, "isolated native fixture allocation");
    fixture_image=image;
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    auto *target = image + target_rva;
    // The COMPLETE 26-byte real native entry, followed by its matching stack
    // restoration. MinHook must relocate its original entry instructions; then
    // the fixture tail-calls our state writer with the same argument registers.
    const std::uint8_t code[]{
        0x48,0x8B,0xC4,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
        0x48,0x8D,0xA8,0xF8,0xFB,0xFF,0xFF,0x48,0x81,0xEC,0xE0,0x04,0x00,0x00,
        0x48,0x81,0xC4,0xE0,0x04,0x00,0x00,0x41,0x5F,0x41,0x5E,0x41,0x5D,0x41,0x5C,0x5D,
        0x48,0xB8,0,0,0,0,0,0,0,0,0xFF,0xE0};
    std::memcpy(target, code, sizeof(code));
    const auto destination = reinterpret_cast<std::uintptr_t>(&original_exit);
    std::memcpy(target + sizeof(code) - 10, &destination, sizeof(destination));
    const auto unchanged = [&] { return std::memcmp(target, code, 26) == 0; };

    photo_exit_guard::Runtime invalid_range;
    require(!invalid_range.install(0, image_size, &before_exit) && unchanged(), "reject missing image without patch");
    photo_exit_guard::Runtime invalid_size;
    require(!invalid_size.install(base, target_rva + 25, &before_exit) && unchanged(), "reject truncated image range");
    photo_exit_guard::Runtime invalid_overflow;
    require(!invalid_overflow.install(std::numeric_limits<std::uintptr_t>::max() - 8, image_size, &before_exit),
            "reject image address overflow");
    photo_exit_guard::Runtime invalid_callback;
    require(!invalid_callback.install(base, image_size, nullptr) && unchanged(), "reject missing callback");
    photo_exit_guard::Runtime not_executable;
    require(!not_executable.install(base, image_size, &before_exit) && unchanged(), "reject non-executable signature memory");
    DWORD old_protection = 0;
    require(VirtualProtect(target, sizeof(code), PAGE_EXECUTE_READWRITE, &old_protection) != 0, "executable fixture page");
    target[12] ^= 1;
    photo_exit_guard::Runtime invalid_signature;
    require(!invalid_signature.install(base, image_size, &before_exit) && target[0] == code[0], "reject changed native signature");
    target[12] ^= 1;
    require(VirtualProtect(target, sizeof(code), PAGE_EXECUTE_READWRITE | PAGE_GUARD, &old_protection) != 0, "guard fixture page");
    photo_exit_guard::Runtime guarded_page;
    require(!guarded_page.install(base, image_size, &before_exit), "reject guarded memory without reading it");
    require(VirtualProtect(target, sizeof(code), PAGE_EXECUTE_READWRITE, &old_protection) != 0, "restore fixture page");
    require(FlushInstructionCache(GetCurrentProcess(), target, sizeof(code)) != 0, "flush fixture instructions");

    // Real normal caller and its actual post-call PhotoActive check. The
    // enclosing fixture supplies only an ABI prologue and both return paths.
    const std::uint8_t normal_prefix[]{0x56,0x48,0x83,0xEC,0x20,0x33,0xF6,0x90,
        0x33,0xD2,0xE8,0x2B,0x53,0,0,0x40,0x38,0x35,0x60,0xD3,0x2A,0x03,
        0x0F,0x84,0x68,0x10,0,0};
    std::memcpy(image+0xC15216,normal_prefix,sizeof(normal_prefix));
    const std::uint8_t continues[]{0xB8,1,0,0,0,0x48,0x83,0xC4,0x20,0x5E,0xC3};
    const std::uint8_t exited[]{0x33,0xC0,0x48,0x83,0xC4,0x20,0x5E,0xC3};
    std::memcpy(image+0xC15232,continues,sizeof(continues));
    std::memcpy(image+0xC1629A,exited,sizeof(exited));
    require(VirtualProtect(image+0xC15000,0x2000,PAGE_EXECUTE_READWRITE,&old_protection)!=0,"normal caller executable fixture");
    image[0xC1521E]^=1;
    photo_exit_guard::Runtime invalid_normal;
    require(!invalid_normal.install(base,image_size,&before_exit,&prepare_exit,&after_exit)&&unchanged(),
        "changed normal retry boundary rejected before native entry mutation");
    photo_exit_guard::Runtime invalid_commit_normal;
    require(!invalid_commit_normal.install(base,image_size,&before_exit,nullptr,&after_exit,&commit_exit)&&unchanged(),
        "commit-only installation also verifies the native normal retry boundary");
    image[0xC1521E]^=1;
    require(FlushInstructionCache(GetCurrentProcess(),image+0xC15000,0x2000)!=0,"flush normal caller fixture");

    photo_exit_guard::Runtime runtime;
    require(runtime.install(base, image_size, &before_exit,&prepare_exit,&after_exit,&commit_exit), runtime.error());
    require(runtime.installed() && runtime.error() == nullptr, "installed state published");
    require(runtime.install(base, image_size, &before_exit,&prepare_exit,&after_exit,&commit_exit), "same installation is idempotent");
    require(!runtime.install(base,image_size,&before_exit,&prepare_exit,&after_exit),"changed final-commit policy is rejected");
    require(!runtime.install(base,image_size,&before_exit),"changed preparation policy is rejected");
    require(!runtime.install(base + 1, image_size, &before_exit), "changed installation is rejected");
    photo_exit_guard::Runtime second_owner;
    require(!second_owner.install(base, image_size, &before_exit), "single process-lifetime owner");
    auto invoke = reinterpret_cast<NativeExit>(target);
    // DL=0 is the normal confirmed exit; DL=1 covers both native forced/reset
    // callers. Upper register bits and otherwise unused argument words survive.
    for (std::uintptr_t immediate : {std::uintptr_t{0}, std::uintptr_t{1}, std::uintptr_t{0x1020304050607000ULL},
                                     std::uintptr_t{0xFFEEDDCCBBAA9901ULL}})
    {
        reset_case();
        const std::array<std::uintptr_t, 4> args{0x1234567890ABCDEFULL, immediate, 0xCAFEBABE13572468ULL, 0xFEDCBA0987654321ULL};
        invoke(args[0], args[1], args[2], args[3]);
        require(callback_calls == 1 && original_calls == 1 && sequence == 4 && prepare_calls==1 && after_calls==1&&commit_calls==1,
            "native original, readiness and cleanup run once");
        require(observed_args == args, "all four argument words preserved through callback and relocated native prologue");
        require(native_active == 0 && native_pauses == 1, "native exit mutations remain intact");
    }
    const auto normal_invoke=reinterpret_cast<unsigned (*)()>(image+0xC15216);
    reset_case();exit_ready=false;
    require(normal_invoke()==1 && last_normal && prepare_calls==1 && callback_calls==0 && original_calls==0 && after_calls==0 &&
        native_active==1 && native_pauses==2 && sequence==0,"normal exit waits without releasing anything and native caller continues Photo");
    exit_ready=true;
    require(normal_invoke()==0 && last_normal && prepare_calls==2 && original_calls==1 && after_calls==1 && sequence==4,
        "normal native retry completes once recovery becomes ready");
    reset_case();commit_ready=false;
    require(normal_invoke()==1&&callback_calls==1&&commit_calls==1&&original_calls==0&&!audio_active&&
            native_active==1&&native_pauses==2,"failed final audio commit keeps normal Photo paused without native teardown");
    reset_case();revoke_in_release=true;
    require(normal_invoke()==1&&callback_calls==1&&commit_calls==0&&original_calls==0&&!audio_active&&
            native_active==1&&native_pauses==2,"release-barrier revocation prevents audio commit and normal native teardown");
    reset_case();revoke_after_activation=true;
    require(normal_invoke()==0&&commit_calls==1&&audio_active&&original_calls==1&&after_calls==1&&native_active==0,
            "revocation after successful activation cannot cancel the native exit handoff");
    for(std::uintptr_t forced:{std::uintptr_t{0},std::uintptr_t{1}})
    {
        reset_case();exit_ready=commit_ready=false;invoke(17,forced,18,19);
        require(!last_normal && original_calls==1 && after_calls==1 && native_active==0 && sequence==4&&commit_calls==1&&!audio_active,
            "unknown or forced caller never vetoes native teardown even when preparation and final commit fail");
    }
    reset_case();revoke_in_release=true;invoke(17,1,18,19);
    require(original_calls==1&&after_calls==1&&commit_calls==0&&!audio_active&&native_active==0,
            "forced teardown still runs when release revokes final activation authorization");
    reset_case();
    block_callback = true;
    auto call = std::async(std::launch::async, [&] { invoke(17, 1, 18, 19); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!callback_entered.load() && std::chrono::steady_clock::now() < deadline) SwitchToThread();
    require(callback_entered.load(), "callback entered on native caller");
    require(call.wait_for(std::chrono::milliseconds(30)) == std::future_status::timeout && original_calls == 0 &&
            native_active == 1 && native_pauses == 2, "original waits for complete release barrier");
    allow_callback = true;
    call.get();
    require(original_calls == 1 && callback_calls == 1 && native_active == 0 && native_pauses == 1,
            "exit continues exactly once after release finishes");
    block_callback=false;
    for(unsigned worker=0;worker<2;++worker)
    {
        reset_case();
        auto migrated=std::async(std::launch::async,[&]{return normal_invoke();});
        require(migrated.get()==0&&prepare_calls==1&&callback_calls==1&&original_calls==1&&after_calls==1,
            "a later native worker receives its own normal-exit authorization");
    }
    {
        native_photo_callback::Scope other_update(native_photo_callback::Kind::update);
        require(static_cast<bool>(other_update),"separate native update owns its callback scope");
        reset_case();
        auto competing=std::async(std::launch::async,[&]{return normal_invoke();});
        require(competing.get()==1&&prepare_calls==0&&callback_calls==0&&original_calls==0&&native_active==1,
            "contending normal exit waits for another native update without releasing clocks");
    }
    // No unload/unhook: the test process exits with the same lifetime contract
    // as the pinned add-on. No game process was opened, suspended, or changed.
    std::printf("Photo exit guard: %u exact-prologue, ABI, normal/forced lifecycle and final-commit checks passed.\n",checks.load());
}
