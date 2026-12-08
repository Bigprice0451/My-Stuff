#pragma once
#include <Windows.h>
#include <MinHook.h>
#include <atomic>
#include <algorithm>
#include "aiming_hud_opacity.hpp"

namespace aiming_hud
{
// Native Flash initialization supplies the movie identity/path. Aim state is
// sampled independently during native UI updates; colorUpdateDelta is not a
// per-frame event. Rendering never changes script state. See AIMING-COMFORT.md.
class Runtime
{
public:
    void request(bool on){enabled_.store(on);}
    void request_opacity(unsigned percent){opacity_percent_.store(std::min(percent,100u),std::memory_order_relaxed);}
    unsigned opacity_percent() const{return opacity_percent_.load(std::memory_order_relaxed);}
    bool requested() const{return enabled_.load();}
    void observe_motion(bool enabled){motion_interest_.store(enabled,std::memory_order_relaxed);}
    bool motion_aiming() const {
        const auto sample=last_motion_aim_.load(std::memory_order_acquire);
        return sample!=0 && GetTickCount64()-sample<180;
    }
    bool ready() const{return ready_.load();}
    const char *error() const{return error_;}
    std::uint64_t updates() const{return updates_.load();}
    std::uint64_t restore_failures() const{return restore_failures_.load();}
    bool install(std::uintptr_t base,std::size_t size)
    {
        if(attempted_)return ready()&&base_==base;
        attempted_=true;
        if(!base||size<0x25D7750||instance_.load())return fail("Aiming HUD: unsupported image.");
        if(!matches(reinterpret_cast<void *>(base+property_rva),std::array<unsigned char,15>{
            0x4C,0x8B,0xDC,0x56,0x57,0x41,0x56,0x48,0x81,0xEC,0x70,0x08,0,0,0x48})||
           !matches(reinterpret_cast<void *>(base+0x10E2950),std::array<unsigned char,15>{
            0x48,0x89,0x5C,0x24,0x20,0x55,0x48,0x8D,0xAC,0x24,0xC0,0xFC,0xFF,0xFF,0x48})||
           !matches(reinterpret_cast<void *>(base+0x199BF2B),std::array<unsigned char,6>{0xFF,0x15,0x17,0xB6,0xC3,0}))
            return fail("Aiming HUD: native signatures differ; original opacity retained.");
        const auto module=GetModuleHandleW(L"iggy_w64_final.dll");
        if(!module)return fail("Aiming HUD: interface runtime unavailable.");
        auto *tick=reinterpret_cast<void *>(GetProcAddress(module,"IggyPlayerTickRS"));
        auto *destroy=reinterpret_cast<void *>(GetProcAddress(module,"IggyPlayerDestroy"));
        api_.root=reinterpret_cast<decltype(api_.root)>(GetProcAddress(module,"IggyPlayerRootPath"));
        api_.name=reinterpret_cast<decltype(api_.name)>(GetProcAddress(module,"IggyValuePathMakeNameRef"));
        api_.get=reinterpret_cast<decltype(api_.get)>(GetProcAddress(module,"IggyValueGetF64RS"));
        api_.set=reinterpret_cast<decltype(api_.set)>(GetProcAddress(module,"IggyValueSetF64RS"));
        if(!matches(destroy,std::array<unsigned char,10>{0x48,0x85,0xC9,0x0F,0x85,0x47,0xDD,0xFA,0xFF,0xC3})||
           !matches(tick,std::array<unsigned char,15>{0x48,0x89,0x5C,0x24,8,0x57,0x48,0x83,0xEC,0x20,0x45,0x33,0xC0,0x48,0x8B})||
           !matches(reinterpret_cast<void *>(api_.root),std::array<unsigned char,8>{0x48,0x83,0xB9,0x40,0x29,0,0,0})||
           !matches(reinterpret_cast<void *>(api_.name),std::array<unsigned char,15>{0x48,0x89,0x5C,0x24,8,0x57,0x48,0x83,0xEC,0x20,0x49,0x8B,0xC0,0x48,0x8B})||
           !matches(reinterpret_cast<void *>(api_.get),std::array<unsigned char,12>{0x40,0x53,0x48,0x83,0xEC,0x40,0x48,0x8D,0x44,0x24,0x30,0x49})||
           !matches(reinterpret_cast<void *>(api_.set),std::array<unsigned char,12>{0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x6C,0x24,0x18,0x56,0x57})||
           !matches(reinterpret_cast<void *>(reinterpret_cast<std::uintptr_t>(api_.set)+0x6C),
                std::array<unsigned char,15>{0x39,0x7C,0x24,0x50,0x40,0x0F,0x94,0xC7,0x48,0x8B,0x5C,0x24,0x58,0x8B,0xC7})||
           read<void *>(reinterpret_cast<void *>(base+0x25D7548),0)!=tick)
            return fail("Aiming HUD: interface ABI differs; original opacity retained.");
        const auto init=MH_Initialize();
        if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)return fail("Aiming HUD: hooks unavailable.");
        const std::array<void *,3> targets{reinterpret_cast<void *>(base+property_rva),tick,destroy};
        if(MH_CreateHook(targets[0],reinterpret_cast<void *>(&property),reinterpret_cast<void **>(&original_property_))!=MH_OK)
            return fail("Aiming HUD: property hook could not be prepared.");
        if(MH_CreateHook(targets[1],reinterpret_cast<void *>(&tick_movie),reinterpret_cast<void **>(&original_tick_))!=MH_OK)
        {MH_RemoveHook(targets[0]);return fail("Aiming HUD: update hook could not be prepared.");}
        if(MH_CreateHook(targets[2],reinterpret_cast<void *>(&destroy_movie),reinterpret_cast<void **>(&original_destroy_))!=MH_OK)
        {MH_RemoveHook(targets[0]);MH_RemoveHook(targets[1]);return fail("Aiming HUD: lifetime hook could not be prepared.");}
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&property),&pinned))
        {for(auto *target:targets)MH_RemoveHook(target);return fail("Aiming HUD: module could not be pinned.");}
        base_=base;is_aiming_=reinterpret_cast<IsAiming>(base+0x10E2950);instance_.store(this);
        for(auto *target:targets)if(MH_EnableHook(target)!=MH_OK)
        {for(auto *undo:targets)MH_DisableHook(undo);return fail("Aiming HUD: activation failed; original opacity retained.");}
        ready_.store(true);error_=nullptr;return true;
    }
private:
    friend struct RuntimeTestAccess;
    using Property=void *(*)(void *,void *,const char *,const void *);
    using Tick=std::uintptr_t (*)(void *);
    using IsAiming=bool (*)(int);
    using Destroy=void (*)(void *);
    static constexpr std::uintptr_t property_rva=0x199D3B0;
    inline static std::atomic<Runtime *> instance_{nullptr};
    Property original_property_=nullptr;Tick original_tick_=nullptr;IsAiming is_aiming_=nullptr;
    Api api_{};std::uintptr_t base_=0;
    std::atomic<bool> enabled_{true},ready_{false};bool attempted_=false;
    const char *error_="Aiming HUD has not initialized.";
    std::atomic_flag snapshot_lock_=ATOMIC_FLAG_INIT;
    struct Snapshot {void *movie=nullptr;std::array<char,path_capacity> path{};ULONGLONG time=0;bool aiming=false;} snapshot_{};
    std::atomic<std::uint64_t> updates_{0},restore_failures_{0};
    std::atomic<std::uint64_t> eligible_updates_{0};
    std::atomic<unsigned> last_status_{0};
    std::atomic<int> last_get_result_{-1};
    std::atomic<double> last_alpha_{0};
    std::atomic<unsigned> opacity_percent_{64};
    Destroy original_destroy_=nullptr;
    FrameOpacity frame_opacity_{};
    // The UI thread owns FrameOpacity. Destruction only invalidates identity;
    // it never accesses UI-owned paths or writes an object being destroyed.
    std::atomic<void *> live_movie_{nullptr};
    std::atomic<void *> known_movie_{nullptr};
    ULONGLONG last_aim_sample_=0;
    bool sampled_aim_=false;
    std::atomic<bool> motion_interest_{false};
    std::atomic<ULONGLONG> last_motion_aim_{0};
    template<class T>static T read(const void *p,std::size_t offset)
    {T value{};std::memcpy(&value,static_cast<const std::byte *>(p)+offset,sizeof value);return value;}
    template<std::size_t N>static bool matches(void *p,const std::array<unsigned char,N> &expected)
    {
        if(!p)return false;
        std::array<unsigned char,N> actual{};SIZE_T count=0;
        return ReadProcessMemory(GetCurrentProcess(),p,actual.data(),N,&count)&&count==N&&actual==expected;
    }
    bool fail(const char *message){error_=message;return false;}
    static void *property(void *context,void *out,const char *path,const void *value)
    {
        auto &self=*instance_.load();
        auto *result=self.original_property_(context,out,path,value);
        if(!self.ready())return result;
        Snapshot current;
        if(!weapon_path(path,current.path))return result;
        current.movie=read<void *>(context,0xB0);
        // This property is written on initialization, not on every aim change.
        // Keep learning while disabled so enabling later needs no HUD reload.
        if(!self.snapshot_lock_.test_and_set(std::memory_order_acquire))
        {self.snapshot_=current;self.known_movie_.store(current.movie,std::memory_order_release);
            self.snapshot_lock_.clear(std::memory_order_release);}
        return result;
    }
    static void destroy_movie(void *movie)
    {
        auto &self=*instance_.load();
        auto *expected=movie;
        self.live_movie_.compare_exchange_strong(expected,nullptr,std::memory_order_acq_rel);
        expected=movie;
        self.known_movie_.compare_exchange_strong(expected,nullptr,std::memory_order_acq_rel);
        self.original_destroy_(movie);
    }
    static __declspec(noinline) std::uintptr_t tick_movie(void *movie)
    {
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        auto &self=*instance_.load();
        if(!self.ready()||caller!=self.base_+0x199BF31)return self.original_tick_(movie);
        return self.update_movie(movie,GetTickCount64());
    }
    std::uintptr_t update_movie(void *movie,ULONGLONG now)
    {
        auto &self=*this;Snapshot current;
        // Always release our previous alpha before native animation, including
        // when the user disables fading or stops aiming.
        if(self.frame_opacity_.movie()!=self.live_movie_.load(std::memory_order_acquire))
            self.frame_opacity_.forget();
        if(!self.frame_opacity_.restore(self.api_,movie))
            self.restore_failures_.fetch_add(1,std::memory_order_relaxed);
        if(!self.frame_opacity_.movie())self.live_movie_.store(nullptr,std::memory_order_release);
        const auto result=self.original_tick_(movie);
        // The game's existing UI-thread aiming predicate also distinguishes
        // firearm recoil from a running hand swing with the HUD fade disabled.
        if ((self.motion_interest_.load(std::memory_order_relaxed) || self.requested()) &&
            (!self.last_aim_sample_ || now-self.last_aim_sample_>=25)) {
            self.sampled_aim_=self.is_aiming_(0);
            self.last_aim_sample_=now;
            self.last_motion_aim_.store(self.sampled_aim_ ? now : 0,std::memory_order_release);
        }
        if(!self.requested()||self.opacity_percent()==100||
           self.known_movie_.load(std::memory_order_acquire)!=movie||
           self.snapshot_lock_.test_and_set(std::memory_order_acquire))return result;
        current=self.snapshot_;self.snapshot_lock_.clear(std::memory_order_release);
        if(current.movie!=movie)return result;
        if(!self.snapshot_lock_.test_and_set(std::memory_order_acquire))
        {self.snapshot_.aiming=self.sampled_aim_;self.snapshot_.time=now;
            self.snapshot_lock_.clear(std::memory_order_release);}
        if(!self.sampled_aim_)return result;
        self.eligible_updates_.fetch_add(1,std::memory_order_relaxed);
        if(self.frame_opacity_.apply(self.api_,movie,current.path,self.opacity_percent()*.01))
        {
            self.live_movie_.store(movie,std::memory_order_release);
            self.updates_.fetch_add(1,std::memory_order_relaxed);
        }
        self.last_status_.store(static_cast<unsigned>(self.frame_opacity_.status),std::memory_order_relaxed);
        self.last_get_result_.store(self.frame_opacity_.get_result,std::memory_order_relaxed);
        self.last_alpha_.store(self.frame_opacity_.original,std::memory_order_relaxed);
        return result;
    }
};
}
