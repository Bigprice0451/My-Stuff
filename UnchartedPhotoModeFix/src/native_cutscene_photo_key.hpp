#pragma once
#include "native_photo_freeze.hpp"
#include "photo_playback_state.hpp"
#include "cinematic_state.hpp"
#include <MinHook.h>
#include <atomic>
#include <algorithm>
#include <mutex>

namespace native_cutscene_photo_key
{
// Native entry owns clocks, audio and the saved cutscene camera. Hidden pause
// uses that same session; Space exits it instead of thawing the free camera.
class Runtime
{
public:
    enum class Action : unsigned { disabled,photo_mode,hidden_pause };
    enum class MenuStatus : unsigned { idle,pending,unavailable };
    using ReadCinematic=std::optional<bool> (*)(std::uintptr_t);
    using ReadMilliseconds=std::uint64_t (*)();
    bool install(std::uintptr_t base,bool hash_verified)
    {
        if(instance_||!base||!hash_verified)return false;
        struct Guard {std::uintptr_t rva;std::array<std::uint8_t,14> bytes;std::size_t size;};
        constexpr Guard guards[]={
            {query_rva,{0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x6C,0x24,0x18,0x56,0x57,0x41,0x56},14},
            {0xC14C04,{0xE8,0xC7,0x30,0xC2,0,0x84,0xC0,0x0F,0x85,0xEC,0x01,0,0},13},
            {0xC14CB2,{0xE8,0x19,0x30,0xC2,0,0x84,0xC0,0x0F,0x85,0x3E,0x01,0,0},13},
            {0xC151EF,{0xE8,0x0C,0x29,0,0,0xEB,0x05},7},
            {0xC15217,{0xE8,0x84,0x41,0,0,0xEB,0x07},7},
            {availability_rva,{0x48,0x8B,0xC4,0x48,0x89,0x58,0x08,0x48,0x89,0x70,0x10,0x48,0x89,0x78},14},
            {0xC15203,{0x84,0xC0,0x0F,0x45,0xD1,0x38,0x15,0x7E,0xD3,0x2A,0x03},11},
            {0xC15F37,{0xE8,0x94,0x1D,0xC2,0,0x84,0xC0,0x0F,0x84,0xB9,0,0,0},13}
        };
        for(const auto &guard:guards)
        {
            std::array<std::uint8_t,14> actual{};SIZE_T copied=0;
            if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(base+guard.rva),
                actual.data(),guard.size,&copied)||copied!=guard.size||
                !std::equal(actual.begin(),actual.begin()+guard.size,guard.bytes.begin()))return false;
        }
        const auto init=MH_Initialize();if(init!=MH_OK&&init!=MH_ERROR_ALREADY_INITIALIZED)return false;
        auto *site=reinterpret_cast<void *>(base+query_rva);
        if(MH_CreateHook(site,reinterpret_cast<void *>(&query),reinterpret_cast<void **>(&original_))!=MH_OK)return false;
        auto *availability_site=reinterpret_cast<void *>(base+availability_rva);
        if(MH_CreateHook(availability_site,reinterpret_cast<void *>(&availability),reinterpret_cast<void **>(&original_availability_))!=MH_OK)
        {MH_RemoveHook(site);return false;}
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&query),&pinned)){MH_RemoveHook(availability_site);MH_RemoveHook(site);return false;}
        base_=base;instance_=this;
        if(MH_EnableHook(site)!=MH_OK||MH_EnableHook(availability_site)!=MH_OK)
        {
            // A callback can be in flight: keep the pinned owner/trampolines,
            // disable both hooks and leave ready false (original behavior).
            MH_DisableHook(site);MH_DisableHook(availability_site);return false;
        }
        ready_.store(true,std::memory_order_release);return true;
    }
    bool ready()const{return ready_.load(std::memory_order_acquire);}
    Action action()const{return action_.load(std::memory_order_relaxed);}
    void select(Action value){action_.store(value,std::memory_order_relaxed);}
    bool requested()const{return action()==Action::photo_mode;}
    bool pause_requested()const{return action()==Action::hidden_pause;}
    bool owns_hidden_session()const{return hidden_session_.load(std::memory_order_relaxed);}
    void request(bool enabled){select(enabled?Action::photo_mode:Action::disabled);}
    bool photo_active()const{return photo_active_.load(std::memory_order_acquire);}
    MenuStatus menu_status()const{return menu_status_.load(std::memory_order_acquire);}
    bool request_from_menu(bool enabled,std::uint64_t focus,std::uint64_t now)
    {
        if(!ready())return false;
        std::lock_guard lock(menu_mutex_);
        if(menu_status()==MenuStatus::pending)return false;
        menu_request_={enabled,focus,now};
        menu_status_.store(MenuStatus::pending,std::memory_order_release);
        menu_queued_.store(true,std::memory_order_release);return true;
    }

    // Called inside the host's pre-original Photo update scope. The expensive
    // cinematic snapshot is taken only on a fresh eligible Space press or its
    // short held-key retry while the native scene slot is being republished.
    void prepare_update(bool controls_allowed,bool space_down,std::uint64_t focus_generation,
                        ReadCinematic read_cinematic=static_cast<ReadCinematic>(&cinematic_state::read_active),
                        ReadMilliseconds read_milliseconds=&milliseconds,bool menu_controls_allowed=false)
    {
        finish_update();
        if(focus_generation!=focus_generation_)
        {key_.update(false,false,false);entry_retry_=false;focus_generation_=focus_generation;}
        if(!ready()) {key_.update(false,false,false);entry_retry_=false;return;}
        std::uint8_t photo_active=0,native_menu=0;
        const bool readable=native_photo::read(base_+0x3EC258C,photo_active)&&
            native_photo::read(base_+0x3EC29E1,native_menu)&&photo_active<=1;
        if(!readable)
        {
            key_.update(false,false,false);entry_retry_=false;
            if(menu_queued_.exchange(false))menu_status_.store(MenuStatus::unavailable);
            return;
        }
        photo_active_.store(photo_active==1,std::memory_order_release);
        updating_=true;
        if(photo_active==0){hidden_session_.store(false);hide_pending_=false;menu_hide_pending_=false;}
        if(menu_queued_.exchange(false,std::memory_order_acq_rel))
        {
            MenuRequest intent;
            {std::lock_guard lock(menu_mutex_);intent=menu_request_;}
            const auto now=read_milliseconds();
            key_.update(false,false,false);entry_retry_=false;
            if(!menu_controls_allowed||native_menu!=0||intent.focus!=focus_generation||
                now<intent.time_ms||now-intent.time_ms>2000)
            {menu_status_.store(MenuStatus::unavailable);return;}
            menu_attempt_=true;menu_target_=intent.enabled;
            if(intent.enabled&&photo_active==0){pending_=true;menu_entry_=true;}
            if(!intent.enabled&&photo_active==1){exit_pending_=true;menu_exit_=true;}
            return;
        }
        if(photo_active==1)
        {
            entry_retry_=false;
            // Turning hidden pause off hands this still-open Photo session
            // back to ordinary playback. Do not exit, move the camera, change
            // its pause state or reopen a menu merely because a preference changed.
            if(action()!=Action::hidden_pause){hidden_session_.store(false);hide_pending_=false;}
            exit_pending_=key_.update(owns_hidden_session(),controls_allowed&&native_menu==0,space_down);
            return;
        }
        const auto requested=action();
        const bool allowed=requested!=Action::disabled&&controls_allowed&&native_menu==0;
        const bool pressed=key_.update(requested!=Action::disabled,allowed,space_down);
        if(!allowed||!space_down||requested!=retry_action_)entry_retry_=false;
        if(!pressed&&!entry_retry_)return;
        const auto now=read_milliseconds(); // No clock or scene reads on an idle key.
        if(pressed){retry_started_=now;retry_action_=requested;}
        else if(now<retry_started_||now-retry_started_>=entry_retry_milliseconds)
        {entry_retry_=false;return;}
        const auto cinematic=read_cinematic?read_cinematic(base_):std::optional<bool>{false};
        // An empty native publication slot is unknown, not gameplay. Allow
        // this same held press to survive that brief interval; a release,
        // focus/menu/option change, known gameplay, or deadline cancels it.
        // No native entry request is retained once a valid scene was read.
        entry_retry_=!cinematic.has_value();
        pending_=cinematic.value_or(false);
        entry_action_=requested;
    }
    // Observe actual native entry, never claim ownership just from a key press.
    void after_update()
    {
        if(!ready()){finish_update();return;}
        std::uint8_t active=0;
        if(!native_photo::read(base_+0x3EC258C,active)||active!=1)
        {hidden_session_.store(false);hide_pending_=false;menu_hide_pending_=false;}
        else
        {
            // Any actual native entry (including F6) retires the held retry.
            // The session may exit again before the next prepare_update.
            entry_retry_=false;
            if(hidden_entry_)
            {
                hidden_session_.store(action()==Action::hidden_pause);
                if(!owns_hidden_session())hide_pending_=false;
                key_.update(false,false,false);
            }
        }
        photo_active_.store(active==1,std::memory_order_release);
        if(menu_attempt_)menu_status_.store((active==1)==menu_target_?MenuStatus::idle:MenuStatus::unavailable,
            std::memory_order_release);
        finish_update();
    }
    // Same native job/thread, immediately after original PhotoUpdate. A request
    // the native path did not consume must never spill into a later update.
    void finish_update()
    {pending_=false;exit_pending_=false;hidden_entry_=false;updating_=false;menu_entry_=menu_exit_=menu_attempt_=false;}
private:
    friend struct TestAccess;
    static std::uint64_t milliseconds(){return GetTickCount64();}
    static constexpr std::uint64_t entry_retry_milliseconds=100;
    bool entry_retry_=false;
    std::uint64_t retry_started_=0;
    Action retry_action_=Action::disabled;
    static constexpr std::uintptr_t query_rva=0x1837CD0;
    static constexpr std::uintptr_t availability_rva=0xC17B00;
    using Query=bool (*)(void *,std::uint32_t,std::uint8_t);
    using Availability=bool (*)(std::uintptr_t,void *,std::uint8_t *,std::uintptr_t);
    Query original_=nullptr;
    Availability original_availability_=nullptr;
    std::uintptr_t base_=0;
    std::atomic<bool> ready_{false};
    std::atomic<Action> action_{Action::disabled};
    std::atomic<bool> hidden_session_{false};
    struct MenuRequest {bool enabled=false;std::uint64_t focus=0,time_ms=0;};
    std::mutex menu_mutex_;
    MenuRequest menu_request_{};
    std::atomic<bool> menu_queued_{false},photo_active_{false};
    std::atomic<MenuStatus> menu_status_{MenuStatus::idle};
    bool menu_hide_pending_=false;
    bool hide_pending_=false;
    photo_playback::FreshKeyPress key_;
    std::uint64_t focus_generation_=0;
    inline static Runtime *instance_=nullptr;
    inline static thread_local bool pending_=false;
    inline static thread_local bool exit_pending_=false,hidden_entry_=false,updating_=false;
    inline static thread_local bool menu_entry_=false,menu_exit_=false,menu_attempt_=false,menu_target_=false;
    inline static thread_local Action entry_action_=Action::disabled;
    static __declspec(noinline) bool query(void *context,std::uint32_t action,std::uint8_t mode)
    {
        auto &self=*instance_;
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        const bool native=self.original_(context,action,mode);
        // Most input queries take this cheap exit: no polling, memory reads,
        // allocations or cinematic checks from unrelated callers.
        if(!self.ready())return native;
        if(updating_&&caller==self.base_+0xC15F3C&&
            (self.menu_hide_pending_||(self.action()==Action::hidden_pause&&
            (hidden_entry_||self.owns_hidden_session())&&self.hide_pending_)))
        {
            std::uint8_t visible=0;
            if(native_photo::read(self.base_+0x3EC258D,visible)&&visible<=1)
            {
                self.hide_pending_=false;self.menu_hide_pending_=false;
                // Use native H handling, including its menu controller calls.
                // Hide once; later real H presses can reveal the options.
                return visible==1;
            }
        }
        if(!pending_||(caller!=self.base_+0xC14C09&&caller!=self.base_+0xC14CB7))return native;
        pending_=false;
        if(menu_entry_)
        {
            // Explicit ReShade intent uses native entry/H processing without
            // adopting the separate Space-to-resume hidden-pause preference.
            if(!native)self.menu_hide_pending_=true;
            return true;
        }
        if(self.action()!=entry_action_||entry_action_==Action::disabled)return native;
        // A simultaneous real F6 retains ordinary Photo Mode behavior.
        if(!native&&entry_action_==Action::hidden_pause)
        {hidden_entry_=true;self.hide_pending_=true;}
        return true;
    }
    static __declspec(noinline) bool availability(std::uintptr_t rcx,void *context,std::uint8_t *reason,std::uintptr_t r9)
    {
        auto &self=*instance_;
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        const bool native=self.original_availability_(rcx,context,reason,r9);
        if(self.ready()&&exit_pending_&&caller==self.base_+0xC151F4&&
            (menu_exit_||(self.action()==Action::hidden_pause&&self.owns_hidden_session())))
        {
            exit_pending_=false;
            // PhotoUpdate handles loss of availability via its normal exit
            // at C15220. This retains the existing retry/rewind/override guard
            // and native camera/audio restoration without an exit dialog.
            return false;
        }
        return native;
    }
};
}
