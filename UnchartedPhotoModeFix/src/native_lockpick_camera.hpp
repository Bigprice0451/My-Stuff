#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <MinHook.h>
#include <atomic>
#include <limits>
#include <mutex>
#include "aim_camera_profile.hpp"
#include "camera_switch.hpp"
#include "camera_curve_transition.hpp"
#include "exploration_camera.hpp"
#include "native_interaction_camera.hpp"
#include "native_ledge_follow.hpp"
#include "native_camera_outfit.hpp"
#include "ledge_entry_camera.hpp"
#include "performance_capture.hpp"

extern "C" {
extern void *native_ledge_damp_return;
extern void *native_ledge_damp_callback;
void native_ledge_damp_call_hook();
}

namespace action_camera
{
// Native-thread adapter for the exact supported executable. The game still
// integrates input, evaluates its curves, performs collision and publishes the
// final camera. No worker calls, final-camera writes or cached actor pointers.
class Runtime
{
public:
    Runtime()=default;
    Runtime(const Runtime &)=delete;
    Runtime &operator=(const Runtime &)=delete;
    bool install(std::uintptr_t base,std::size_t size)
    {
        if(attempted_)return ready()&&base_==base;
        attempted_=true;
        if(instance_.load()||!base||base>std::numeric_limits<std::uintptr_t>::max()-size)
            return fail("Action camera: invalid image or duplicate owner.");
        if(!matches(base,size,reader_rva,std::array<std::uint8_t,20>{
            0x48,0x89,0x5C,0x24,0x18,0x56,0x57,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xEC,0x40,0x04,0x00,0x00})||
           !matches(base,size,start_rva,std::array<std::uint8_t,21>{
            0x48,0x8B,0xC4,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xEC,0x20,0x03,0x00,0x00})||
           !matches(base,size,target_rva,std::array<std::uint8_t,20>{
            0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xEC,0x50})||
           !matches(base,size,eye_rva,std::array<std::uint8_t,20>{
            0x48,0x8B,0xC4,0x48,0x89,0x58,0x08,0x48,0x89,0x68,0x10,0x48,0x89,0x70,0x18,0x57,0x48,0x83,0xEC,0x60})||
           !matches(base,size,0x77F071,std::array<std::uint8_t,14>{
            0x48,0x8D,0x91,0xC0,0x05,0x00,0x00,0x44,0x8B,0x81,0x1C,0x01,0x00,0x00})||
           !matches(base,size,0x774157,std::array<std::uint8_t,10>{
            0xC7,0x86,0x0C,0x05,0x00,0x00,0x00,0x00,0x00,0x3F})||
           !matches(base,size,0x77C595,std::array<std::uint8_t,9>{
            0xC4,0xC1,0x7A,0x11,0x86,0x0C,0x05,0x00,0x00})||
           !matches(base,size,0x77F2F0,std::array<std::uint8_t,12>{
            0x8B,0x82,0x18,0x01,0x00,0x00,0x89,0x81,0x18,0x01,0x00,0x00})||
           !matches(base,size,0x77C4CC,std::array<std::uint8_t,9>{
            0xC4,0xC1,0x7A,0x10,0x86,0xD8,0x06,0x00,0x00})||
           !matches(base,size,zoom_copy_rva,std::array<std::uint8_t,20>{
            0x8B,0x02,0x89,0x01,0x8B,0x42,0x04,0x89,0x41,0x04,0x8B,0x42,0x08,0x89,0x41,0x08,0x8B,0x42,0x0C,0x89})||
           !matches(base,size,0x795500,std::array<std::uint8_t,18>{
            0x49,0x8D,0x8E,0xA0,0x08,0x00,0x00,0x49,0x8B,0xD7,0xC5,0xF8,0x77,0xE8,0xCE,0x00,0x00,0x00})||
           !matches(base,size,0x79C194,std::array<std::uint8_t,18>{
            0x48,0x8D,0x8E,0xA0,0x08,0x00,0x00,0x48,0x8B,0xD7,0xC5,0xF8,0x77,0xE8,0x3A,0x94,0xFF,0xFF})||
           !matches(base,size,sway_rva,std::array<std::uint8_t,19>{
            0x48,0x8B,0xC4,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xEC,0x70,0x05,0,0})||
           !matches(base,size,0x798342,std::array<std::uint8_t,7>{0x49,0x8D,0x8E,0xF0,0x09,0,0})||
           !matches(base,size,0x799500,std::array<std::uint8_t,7>{0x49,0x8D,0x8E,0xF0,0x09,0,0})||
           !matches(base,size,0x79F42B,std::array<std::uint8_t,7>{0x48,0x8D,0x8F,0xF0,0x09,0,0})||
           !matches(base,size,focus_rva,std::array<std::uint8_t,15>{
            0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xEC,0x40})||
           !matches(base,size,0x7723E0,std::array<std::uint8_t,16>{
            0x48,0x8B,0x81,0x08,0x01,0,0,0x45,0x33,0xC9,0x45,0x8B,0xD1,0x48,0x85,0xC0})||
           !matches(base,size,0x18B7086,std::array<std::uint8_t,24>{
            0x3B,0x01,0x73,0x55,0x41,0x0F,0xB6,0xC0,0x4C,0x8B,0x41,0x10,
            0x48,0x8D,0x1C,0x40,0x48,0xC1,0xE3,0x04,0x48,0x03,0x59,0x08})||
           !matches(base,size,0x1687C9A,std::array<std::uint8_t,8>{0x48,0x83,0xB9,0xE0,0,0,0,0})||
           !matches(base,size,0x1687CB6,std::array<std::uint8_t,18>{
            0x48,0x8B,0x44,0xC1,0x40,0x4C,0x0F,0xA3,0xC0,0x72,0x07,0x8B,0xD7,0xE8,0xA8,0xFC,0xFF,0xFF})||
           !matches(base,size,0x1687CC8,std::array<std::uint8_t,14>{
            0x48,0x8B,0xC7,0x48,0xC1,0xE0,0x05,0x48,0x03,0x83,0xD8,0,0,0})||
           !vtable_matches(base,size,edge_vtable,0x71FB10)||
           !vtable_matches(base,size,strafe_vtable,0x7783B0))
            return fail("Action camera: native signatures differ; original camera retained.");
        const auto status=MH_Initialize();
        if(status!=MH_OK&&status!=MH_ERROR_ALREADY_INITIALIZED)
            return fail("Action camera: hook library unavailable.");
        const std::array<std::uintptr_t,7> rvas{reader_rva,start_rva,target_rva,eye_rva,zoom_copy_rva,sway_rva,focus_rva};
        const std::array<void *,7> replacements{reinterpret_cast<void *>(&read_settings),reinterpret_cast<void *>(&start_camera),
            reinterpret_cast<void *>(&target_position),reinterpret_cast<void *>(&eye_position),reinterpret_cast<void *>(&copy_zoom_settings),reinterpret_cast<void *>(&procedural_sway),reinterpret_cast<void *>(&focus_position)};
        const std::array<void **,7> originals{reinterpret_cast<void **>(&original_),reinterpret_cast<void **>(&original_start_),
            reinterpret_cast<void **>(&original_target_),reinterpret_cast<void **>(&original_eye_),reinterpret_cast<void **>(&original_zoom_copy_),reinterpret_cast<void **>(&original_sway_),reinterpret_cast<void **>(&original_focus_)};
        unsigned prepared=0;
        for(;prepared<rvas.size();++prepared)
            if(MH_CreateHook(reinterpret_cast<void *>(base+rvas[prepared]),replacements[prepared],originals[prepared])!=MH_OK)break;
        if(prepared!=rvas.size())
        {
            while(prepared)MH_RemoveHook(reinterpret_cast<void *>(base+rvas[--prepared]));
            return fail("Action camera: hooks could not be prepared.");
        }
        HMODULE pinned=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&read_settings),&pinned))
        {
            for(auto rva:rvas)MH_RemoveHook(reinterpret_cast<void *>(base+rva));
            return fail("Action camera: module could not be pinned.");
        }
        base_=base;instance_.store(this,std::memory_order_release);
        for(auto rva:rvas)
            if(MH_EnableHook(reinterpret_cast<void *>(base+rva))!=MH_OK)
            {
                // A callback may already be in flight: retain pinned trampolines
                // and the closed ready gate, rather than freeing executable code.
                for(auto undo:rvas)MH_DisableHook(reinterpret_cast<void *>(base+undo));
                return fail("Action camera: activation failed; original camera retained.");
            }
        ready_.store(true,std::memory_order_release);error_=nullptr;
        install_settling(base,size);interactions_.initialize(base);
        LARGE_INTEGER frequency{};
        entry_frequency_=matches(base,size,0x1E8D731,std::array<std::uint8_t,7>{0x4D,0x8B,0x9F,0xC0,0,0,0})&&
            QueryPerformanceFrequency(&frequency)?static_cast<double>(frequency.QuadPart):0.;
        return true;
    }
    struct Diagnostics
    {
        std::uint64_t activations=0,frames=0;
        std::uint32_t settings=0;
        Activity activity=Activity::none;
    };
    Diagnostics diagnostics() const
    {return {activations_.load(),frames_.load(),last_settings_.load(),last_activity_.load()};}
    bool ready() const{return ready_.load(std::memory_order_acquire);}
    bool settling_ready() const{return settling_ready_.load(std::memory_order_acquire);}
    const char *settling_error() const{return settling_error_.load(std::memory_order_acquire);}
    const char *error() const{return error_;}
    void request(bool on,bool opposite){view_.store(choice(on,opposite));}
    void request_ledge(bool on,bool opposite,unsigned vertical_percent=default_ledge_vertical_percent)
    {ledge_vertical_percent_.store(std::clamp(vertical_percent,10u,100u));ledge_view_.store(choice(on,opposite));}
    void request_aim(bool on){aim_enabled_.store(on);}
    void request_aim_bob(bool reduce){reduce_aim_bob_.store(reduce);}
    void request_outfit_gate(bool use_original){use_original_for_other_outfits_.store(use_original);}
    bool interactions_ready() const{return ready()&&interactions_.ready();}
    bool animated_interactions_ready() const{return interactions_.animated_ready();}
    void request_interactions(bool levers,int side,bool map,bool phone=false)
    {interactions_.request(levers,static_cast<interaction_camera::Side>(std::clamp(side,0,2)),map,phone);}
    void request_cutscene_hold(float weight) {interactions_.request_cutscene_hold(weight);}
    bool request_exploration(double now) {return ready()&&exploration_.request(base_,now);}
    bool exploration_active() const {return exploration_.active();}
    void validate_exploration(bool photo)
    {if(photo)exploration_.cancel();else exploration_.validate(base_);}
    void request_weight(float weight)
    {
        weight=std::isfinite(weight)?std::clamp(weight,0.f,1.f):1.f;
        if(weight!=1.f)transition_used_.store(true,std::memory_order_relaxed);
        custom_weight_.store(weight,std::memory_order_relaxed);interactions_.request_weight(weight);
    }
private:
    using Reader=void *(*)(void *,void *,std::uint32_t,std::uint32_t);
    using Start=void *(*)(void *,void *,const void *);
    // Both callbacks return their explicit output pointer. Stack arguments 5/6
    // differ: target takes arc + up-vector pointer; eye takes arc + float scale.
    using Target=void *(*)(void *,void *,const void *,const void *,float,const void *);
    using Eye=void *(*)(void *,void *,const void *,const void *,float,float);
    using Focus=void *(*)(void *,void *,const void *,const void *,void *);
    static constexpr std::uintptr_t focus_rva=0x77FBF0;
    using ZoomCopy=std::uintptr_t (*)(void *,const void *);
    using Sway=void *(*)(void *,void *,const void *,const void *,void *);
    static constexpr std::uintptr_t sway_rva=0x793000;
    static constexpr std::uintptr_t reader_rva=0x784EC0,start_rva=0x773680;
    static constexpr std::uintptr_t target_rva=0x77C850,eye_rva=0x77C920;
    static constexpr std::uintptr_t zoom_copy_rva=0x7955E0,zoom_vtable=0x2992170;
    static constexpr std::uintptr_t edge_vtable=0x2985388,strafe_vtable=0x298E820;
    inline static std::atomic<Runtime *> instance_{nullptr};
    Reader original_=nullptr;Start original_start_=nullptr;
    Target original_target_=nullptr;Eye original_eye_=nullptr;
    std::uintptr_t base_=0;
    bool attempted_=false;
    std::atomic<bool> ready_{false};
    std::atomic<View> view_{View::rear_quarter},ledge_view_{View::rear_quarter};
    const char *error_="Action cameras have not initialized.";
    std::atomic<std::uint64_t> activations_{0},frames_{0};
    std::atomic<std::uint32_t> last_settings_{0};
    std::atomic<Activity> last_activity_{Activity::none};
    // Append fields: the recorder's existing diagnostic prefix remains stable.
    ZoomCopy original_zoom_copy_=nullptr;
    std::atomic<bool> aim_enabled_{true};
    std::atomic<unsigned> ledge_vertical_percent_{default_ledge_vertical_percent};
    std::atomic<bool> reduce_aim_bob_{false};
    std::atomic<bool> use_original_for_other_outfits_{true};
    Sway original_sway_=nullptr;
    std::atomic<std::uint64_t> sway_bypasses_{0};
    Focus original_focus_=nullptr;
    std::atomic<std::uint64_t> hip_follow_updates_{0};
    std::atomic<float> hip_follow_shift_{0};
    using Damp=void *(*)(void *,void *,const void *,const void *,float,float);
    static constexpr std::uintptr_t damp_rva=0x1D5560;
    Damp original_damp_=nullptr;
    void *damp_call_trampoline_=nullptr; // Retained by MinHook; not a callable kernel.
    std::atomic<bool> settling_ready_{false};
    std::atomic<const char *> settling_error_{"Faster ledge settling has not initialized."};
    interaction_camera::Runtime interactions_{};
    double entry_frequency_=0;
    struct Entry
    {
        const void *camera=nullptr;
        std::uint32_t generation=0;
        double touched=0;
        ledge_entry::Transition transition{};
    };
    struct Entries {std::array<Entry,4> items{};};
    Entries entries_{};
    std::mutex entry_mutex_;
    Entries &entries() noexcept {return entries_;}
    // Appended after the recorder's established diagnostic prefix.
    std::atomic<float> custom_weight_{1};
    std::atomic<bool> transition_used_{false};
    CurveTransition curves_{};
    exploration_camera::Runtime exploration_{};
    // Callers hold entry_mutex_. Camera jobs migrate between engine workers;
    // activation and subsequent curve queries must use the same transition.
    Entry *entry(void *camera)
    {
        if(entry_frequency_<=0||!camera)return nullptr;
        const auto generation=ledge_follow::field<std::uint32_t>(camera,0xBC);
        if(!generation)return nullptr;
        for(auto &item:entries().items)
            if(item.camera==camera&&item.generation==generation)return &item;
        return nullptr; // Copies and ordinary getters never arm a transition.
    }
    void arm_entry(void *camera)
    {
        std::lock_guard guard(entry_mutex_);
        if(entry_frequency_<=0||ledge_follow::field<std::uintptr_t>(camera,0)!=base_+edge_vtable)return;
        const auto generation=ledge_follow::field<std::uint32_t>(camera,0xBC);
        if(!generation)return;
        LARGE_INTEGER tick{};if(!QueryPerformanceCounter(&tick))return;
        auto &items=entries().items;
        auto *slot=entry(camera);
        if(!slot)slot=&*std::min_element(items.begin(),items.end(),[](const Entry &a,const Entry &b){return a.touched<b.touched;});
        *slot={};slot->camera=camera;slot->generation=generation;
        slot->touched=tick.QuadPart/entry_frequency_;slot->transition.arm(slot->touched);
    }
    void update_entry(void *camera)
    {
        std::lock_guard guard(entry_mutex_);
        auto *slot=entry(camera);if(!slot||!slot->transition.pending())return;
        LARGE_INTEGER tick{};if(!QueryPerformanceCounter(&tick))return;
        slot->touched=tick.QuadPart/entry_frequency_;
        Vector forward{};
        const bool hanging=ledge_follow::hanging_forward(camera,base_,forward);
        slot->transition.update(slot->touched,hanging,forward,ledge_follow::field<Vector>(camera,0x330));
    }
    void apply_entry(void *camera,Vector &input)
    {
        std::lock_guard guard(entry_mutex_);
        if(auto *slot=entry(camera))slot->transition.apply(input);
    }
    void install_settling(std::uintptr_t base,std::size_t size)
    {
        // Optional enhancement: none of its failures can roll back the seven
        // established camera hooks or mark ledge/lockpicking unavailable.
        if(!matches(base,size,damp_rva,std::array<std::uint8_t,21>{
            0x48,0x83,0xEC,0x48,0xC5,0xFA,0x10,0x4C,0x24,0x78,0xC5,0xF2,0x59,0x6C,0x24,0x70,0xC4,0xC1,0x78,0x10,0})||
           !matches(base,size,0x7204E3,std::array<std::uint8_t,24>{
            0x49,0x8D,0x8E,0x30,0x70,0,0,0xC5,0xFA,0x11,0x7C,0x24,0x28,
            0xC5,0xFA,0x11,0x74,0x24,0x20,0xE8,0x65,0x50,0xAB,0xFF}))
        {settling_error_="Faster ledge settling: signature differs; base cameras retained.";return;}
        auto *site=reinterpret_cast<void *>(base+0x7204F6);
        // The shared kernel starts with AVX that MinHook 1.3.4 cannot decode.
        // Hook only this five-byte CALL; the kernel remains entirely original.
        if(MH_CreateHook(site,reinterpret_cast<void *>(&native_ledge_damp_call_hook),&damp_call_trampoline_)!=MH_OK)
        {settling_error_="Faster ledge settling: call hook unavailable; base cameras retained.";return;}
        original_damp_=reinterpret_cast<Damp>(base+damp_rva);
        native_ledge_damp_return=reinterpret_cast<void *>(base+0x7204FB);
        native_ledge_damp_callback=reinterpret_cast<void *>(&damp_anchor);
        if(MH_EnableHook(site)!=MH_OK)
        {
            MH_DisableHook(site); // Other seven hooks remain active.
            settling_error_="Faster ledge settling: activation failed; base cameras retained.";return;
        }
        settling_ready_.store(true,std::memory_order_release);settling_error_=nullptr;
    }
    // A rejected outfit is remembered only for this callback. Native inverse-arc
    // queries revisit target/eye many times: do not repeat the actor walk in
    // the interaction fallback after selection already rejected it. No actor
    // pointer or decision survives into another callback.
    struct Selection {Activity activity=Activity::none;View view=View::original;bool outfit_denied=false;};
    static View choice(bool on,bool opposite)
    {return !on?View::original:opposite?View::opposite_rear_quarter:View::rear_quarter;}
    bool fail(const char *message){error_=message;return false;}
    static bool mapped(std::uintptr_t address,std::size_t length,bool executable)
    {
        if(!address||!length||address>std::numeric_limits<std::uintptr_t>::max()-length)return false;
        MEMORY_BASIC_INFORMATION page{};
        if(!VirtualQuery(reinterpret_cast<void *>(address),&page,sizeof(page))||page.State!=MEM_COMMIT||
            (page.Protect&(PAGE_NOACCESS|PAGE_GUARD)))return false;
        const auto start=reinterpret_cast<std::uintptr_t>(page.BaseAddress);
        if(address<start||address-start>page.RegionSize||length>page.RegionSize-(address-start))return false;
        const auto protection=page.Protect&255;
        return executable?(protection==PAGE_EXECUTE_READ||protection==PAGE_EXECUTE_READWRITE||protection==PAGE_EXECUTE_WRITECOPY):
            (protection==PAGE_READWRITE||protection==PAGE_WRITECOPY);
    }
    template<std::size_t N>static bool matches(std::uintptr_t base,std::size_t size,std::uintptr_t rva,const std::array<std::uint8_t,N> &bytes)
    {return rva<=size&&N<=size-rva&&mapped(base+rva,N,true)&&!std::memcmp(reinterpret_cast<void *>(base+rva),bytes.data(),N);}
    static bool vtable_matches(std::uintptr_t base,std::size_t size,std::uintptr_t rva,std::uintptr_t update)
    {
        if(rva>size||0x310>size-rva)return false;
        for(const auto &pair:std::array<std::array<std::uintptr_t,2>,4>{{{0x1F0,update},{0x2F8,focus_rva},{0x300,target_rva},{0x308,eye_rva}}})
        {
            std::uintptr_t value=0;SIZE_T copied=0;
            if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(base+rva+pair[0]),&value,8,&copied)||
                copied!=8||value!=base+pair[1])return false;
        }
        return true;
    }
    Selection selection(void *camera) const
    {
        if(!ready())return {};
        if(view_.load()==View::original&&ledge_view_.load()==View::original)return {};
        if(!camera)return {};
        // Every caller is a guarded native callback whose original has already
        // used this live controller. Check its identity, not the Windows heap.
        const auto *bytes=static_cast<const std::byte *>(camera);
        std::uintptr_t type=0;std::uint32_t id=0;
        std::memcpy(&type,bytes,8);
        if(type!=base_+edge_vtable&&type!=base_+strafe_vtable)return {};
        std::memcpy(&id,bytes+0x11C,4);
        const auto activity=type==base_+edge_vtable?Activity::ledge:type==base_+strafe_vtable?
            (is_lockpicking(id)?Activity::lockpicking:id==ledge_hang_settings?Activity::ledge:Activity::none):Activity::none;
        const auto view=(activity==Activity::ledge?ledge_view_:view_).load();
        if(!enabled(activity,view))return {};
        if(!camera_outfit::allows_custom_camera(camera,base_,use_original_for_other_outfits_.load()))
            return {Activity::none,View::original,true};
        return {activity,view};
    }
    static void *read_settings(void *camera,void *destination,std::uint32_t id,std::uint32_t spawner_id)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_settings);
        auto *self=instance_.load();
        void *spawner=self->original_(camera,destination,id,spawner_id);
        const auto selected=self->selection(camera);
        if(!enabled(selected.activity,selected.view))return spawner;
        // Native activation reads directly into its owned settings prefix.
        // Re-querying the same large heap for camera + destination + start
        // adds three synchronous region scans to an ordinary ledge entry.
        // Other destinations retain the write-mapping guard.
        const bool owned=destination==static_cast<std::byte *>(camera)+0x5C0;
        if(owned||mapped(reinterpret_cast<std::uintptr_t>(destination),settings_prefix_size,false))
        {
            if(owned)self->curves_.remember(camera,static_cast<std::byte *>(destination));
            if(CurveTransition::apply_weight(static_cast<std::byte *>(destination),selected.activity,selected.view,
                self->ledge_vertical_percent_.load(),self->custom_weight_.load(std::memory_order_relaxed)))
            {self->last_settings_.store(id);self->last_activity_.store(selected.activity);}
        }
        return spawner;
    }
    static void *start_camera(void *camera,void *output,const void *instance)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_start);
        auto *self=instance_.load();void *result=self->original_start_(camera,output,instance);
        if(timing.recording()&&camera&&self->ready())
        {
            const auto *data=static_cast<const std::byte *>(camera);
            const auto type=ledge_follow::field<std::uintptr_t>(data,0);
            timing.tag(performance_capture::EventKind::camera_start,
                       ledge_follow::field<std::uint32_t>(data,0x11C),type-self->base_);
        }
        const auto selected=self->selection(camera);
        auto *bytes=static_cast<std::byte *>(camera);
        if(self->custom_weight_.load(std::memory_order_relaxed)>0&&enabled(selected.activity,selected.view)&&unrestricted(bytes+0x5C0))
        {
            // Native current/desired arc coordinates. Only activation sets them;
            // ordinary updates, cloned controllers and preset reloads retain pan.
            number(bytes,0x500,0.5f);number(bytes,0x50C,0.5f);
            if(selected.activity==Activity::ledge)self->arm_entry(camera);
            self->activations_.fetch_add(1);
        }
        return result;
    }
    static bool direction(Runtime &self,void *camera,const void *native,Selection &selected,Vector &rotated)
    {
        // The native caller owns this live controller for the duration of its
        // virtual callback (the original immediately reads it too). Recheck its
        // exact type/settings and current toggles, without a VirtualQuery or a
        // cached pointer. VirtualQuery scans a large native heap region here:
        // ~0.4-0.5 ms per call, multiplied by all 16 inverse-arc candidates.
        // Mapping guards remain on unfamiliar settings destinations and install.
        selected=self.selection(camera);
        if(!enabled(selected.activity,selected.view)||!native||
            !unrestricted(static_cast<std::byte *>(camera)+0x5C0))return false;
        Vector input{};std::memcpy(input.data(),native,sizeof(input));
        if(selected.activity==Activity::ledge)
            self.apply_entry(camera,input);
        if(!orbit(input,selected.activity,selected.view,rotated))return false;
        const float weight=self.custom_weight_.load(std::memory_order_relaxed);
        if(weight<=0){std::memcpy(rotated.data(),native,sizeof(rotated));return true;}
        if(weight<1)
        {
            Vector original{};std::memcpy(original.data(),native,sizeof(original));
            // Blend the horizontal angle, not a chord through the character.
            const float delta=std::atan2(original[2]*rotated[0]-original[0]*rotated[2],
                original[0]*rotated[0]+original[2]*rotated[2])*weight;
            const float c=std::cos(delta),s=std::sin(delta);
            rotated={c*original[0]+s*original[2],original[1],-s*original[0]+c*original[2],original[3]};
        }
        return true;
    }
    static void *focus_position(void *camera,void *output,const void *other,const void *direction,void *anchor)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_focus);
        auto &self=*instance_.load();
        const auto selected=self.selection(camera);
        if(self.transition_used_.load(std::memory_order_relaxed)&&enabled(selected.activity,selected.view))
            self.curves_.refresh(camera,selected.activity,selected.view,self.ledge_vertical_percent_.load(),
                self.custom_weight_.load(std::memory_order_relaxed));
        void *result=self.original_focus_(camera,output,other,direction,anchor);
        if(timing.recording()&&camera)
        {
            const auto type=ledge_follow::field<std::uintptr_t>(camera,0);
            const auto id=ledge_follow::field<std::uint32_t>(camera,0x11C);
            timing.tag(performance_capture::EventKind::camera_query,reinterpret_cast<std::uintptr_t>(camera),id);
            performance_capture::observe_activity(type==self.base_+edge_vtable?2:
                type==self.base_+strafe_vtable?(is_lockpicking(id)?4:id==ledge_hang_settings?1:0):0);
        }

        if(selected.outfit_denied||(selected.activity==Activity::none&&
           !camera_outfit::allows_custom_camera(camera,self.base_,self.use_original_for_other_outfits_.load())))return result;
        if(output&&result==output)
        {
            const void *focus_direction=direction?direction:static_cast<const std::byte *>(camera)+0x330;
            self.interactions_.adjust_focus(camera,output,focus_direction,selected.activity!=Activity::none,
                [&](interaction_camera::Vector &reference){
                    const float arc=ledge_follow::field<float>(camera,0x500);
                    const float scale=ledge_follow::field<float>(camera,0x51C);
                    if(!std::isfinite(arc)||arc<0||arc>1||!std::isfinite(scale)||scale<=0||scale>10)return false;
                    return self.original_eye_(camera,reference.data(),output,focus_direction,arc,scale)==reference.data();});
        }
        if(selected.activity!=Activity::ledge||!output||result!=output||
            !unrestricted(static_cast<const std::byte *>(camera)+0x5C0))return result;
        self.update_entry(camera);
        Vector pelvis{},focus{};
        if(!ledge_follow::published_pelvis(camera,self.base_,pelvis))return result;
        std::memcpy(focus.data(),output,sizeof(focus));const float previous=focus[1];
        if(ledge_follow::adjust(focus,pelvis))
        {
            // Upstream of both curves and native collision/blending. All inverse
            // arc candidates see the same focus; evaluation count cannot add drift.
            focus[1]=previous+(focus[1]-previous)*self.custom_weight_.load(std::memory_order_relaxed);
            std::memcpy(output,focus.data(),sizeof(focus));
            self.hip_follow_shift_.store(focus[1]-previous,std::memory_order_relaxed);
            self.hip_follow_updates_.fetch_add(1,std::memory_order_relaxed);
        }
        return result;
    }
    static __declspec(noinline) void *damp_anchor(void *velocity,void *output,const void *current,const void *target,float delta,float rate)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_damp);
        auto &self=*instance_.load();
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        if(!self.settling_ready()||caller!=self.base_+0x7204FB||!velocity||!output||!current||!target)
            return self.original_damp_(velocity,output,current,target,delta,rate);
        // This exact call owns Edge's +7030 velocity and +70F0 anchor.
        // The shared damp function has many unrelated users; none are changed.
        const auto *camera=static_cast<const std::byte *>(velocity)-0x7030;
        const auto selected=self.selection(const_cast<std::byte *>(camera));
        if(selected.activity!=Activity::ledge||ledge_follow::field<std::uintptr_t>(camera,0)!=self.base_+edge_vtable||
            ledge_follow::field<std::uint32_t>(camera,0x128)!=0||!unrestricted(camera+0x5C0))
            return self.original_damp_(velocity,output,current,target,delta,rate);
        Vector from{},to{},fast_velocity{},fast_output{};
        std::memcpy(from.data(),current,sizeof(from));std::memcpy(to.data(),target,sizeof(to));
        std::memcpy(fast_velocity.data(),velocity,sizeof(fast_velocity));
        const float full_rate=ledge_follow::downward_rate(from,to,delta,rate);
        const float weight=self.custom_weight_.load(std::memory_order_relaxed);
        const float faster=weight>=1?full_rate:rate+(full_rate-rate)*weight;
        const bool finite=std::all_of(fast_velocity.begin(),fast_velocity.end(),[](float v){return std::isfinite(v);});
        if(faster==rate||!finite)return self.original_damp_(velocity,output,current,target,delta,rate);
        // The guarded native kernel only writes output/velocity. Evaluate a
        // scratch copy, then retain its vertical result only. Native X/Z/W,
        // collision, manual arcs and the once-per-frame elapsed time survive.
        self.original_damp_(fast_velocity.data(),fast_output.data(),from.data(),to.data(),delta,faster);
        void *result=self.original_damp_(velocity,output,current,target,delta,rate);
        if(result==output&&std::isfinite(fast_velocity[1])&&std::isfinite(fast_output[1]))
        {
            std::memcpy(static_cast<std::byte *>(velocity)+4,&fast_velocity[1],4);
            std::memcpy(static_cast<std::byte *>(output)+4,&fast_output[1],4);
        }
        return result;
    }
    static void *target_position(void *camera,void *output,const void *focus,const void *native,float arc,const void *up)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_target);
        auto *self=instance_.load();Selection selected;alignas(16) Vector rotated{};
        const bool adjusted=direction(*self,camera,native,selected,rotated);
        void *result=self->original_target_(camera,output,focus,adjusted?rotated.data():native,arc,up);
        if(adjusted&&result==output&&output)
        {
            Vector target{};std::memcpy(target.data(),output,sizeof(target));
            bool valid=true;for(float v:target)valid=valid&&std::isfinite(v);
            if(valid)
            {
                const auto native_target=target;
                offset_target(target,rotated,selected.activity,selected.view);
                camera_switch::blend_point(target.data(),native_target.data(),self->custom_weight_.load(std::memory_order_relaxed));
                std::memcpy(output,target.data(),sizeof(target));
            }
        }
        if(result==output&&!selected.outfit_denied&&(selected.activity!=Activity::none||
           camera_outfit::allows_custom_camera(camera,self->base_,self->use_original_for_other_outfits_.load())))
        {
            self->interactions_.adjust_compact(camera,output,focus,native,selected.activity!=Activity::none,
                [&](interaction_camera::Framing &reference){return self->compact_reference(camera,focus,reference);});
            self->interactions_.adjust(false,camera,output,focus,native,selected.activity!=Activity::none,
                [&](float entry_arc,interaction_camera::Vector &reference){self->original_target_(camera,reference.data(),focus,native,entry_arc,up);});
        }
        if(result==output&&selected.activity==Activity::none&&!selected.outfit_denied)
            self->exploration_.apply(self->base_,camera,output,focus,native,GetTickCount64()/1000.,
                [&](interaction_camera::Framing &reference){return self->compact_reference(camera,focus,reference);});
        return result;
    }
    static void *eye_position(void *camera,void *output,const void *focus,const void *native,float arc,float scale)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_eye);
        auto *self=instance_.load();Selection selected;alignas(16) Vector rotated{};
        const bool adjusted=direction(*self,camera,native,selected,rotated);
        if(adjusted)self->frames_.fetch_add(1,std::memory_order_relaxed);
        void *result=self->original_eye_(camera,output,focus,adjusted?rotated.data():native,arc,scale);
        if(result==output&&!selected.outfit_denied&&(selected.activity!=Activity::none||
           camera_outfit::allows_custom_camera(camera,self->base_,self->use_original_for_other_outfits_.load())))
        {
            self->interactions_.adjust_compact(camera,output,focus,native,selected.activity!=Activity::none,
                [&](interaction_camera::Framing &reference){return self->compact_reference(camera,focus,reference);});
            self->interactions_.adjust(true,camera,output,focus,native,selected.activity!=Activity::none,
                [&](float entry_arc,interaction_camera::Vector &reference){self->original_eye_(camera,reference.data(),focus,native,entry_arc,scale);});
        }
        if(result==output&&selected.activity==Activity::none&&!selected.outfit_denied)
            self->exploration_.apply(self->base_,camera,output,focus,native,GetTickCount64()/1000.,
                [&](interaction_camera::Framing &reference){return self->compact_reference(camera,focus,reference);});
        return result;
    }
    bool compact_reference(void *camera,const void *focus,interaction_camera::Framing &reference)
    {
        const auto *p=static_cast<const std::byte *>(camera);
        const float arc=scalar(p,0x500),scale=scalar(p,0x51C);
        if(!std::isfinite(arc)||arc<0||arc>1||!std::isfinite(scale)||scale<=0||scale>4)return false;
        const auto *direction=p+0x330; // Canonical pan, never the first hypothetical collision query.
        const Vector up{0,1,0,0};
        return original_eye_(camera,reference.eye.data(),focus,direction,arc,scale)==reference.eye.data()&&
            original_target_(camera,reference.target.data(),focus,direction,arc,up.data())==reference.target.data();
    }
    static __declspec(noinline) void *procedural_sway(void *state,void *out,const void *input,const void *time,void *player)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_sway);
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        auto &self=*instance_.load();
        if(timing.recording()&&
            (caller==self.base_+0x798362||caller==self.base_+0x799517||caller==self.base_+0x79F43F))
            performance_capture::observe_activity(8);
        if(timing.recording()&&state&&caller==self.base_+0x799517)
        {
            const auto *camera=static_cast<const std::byte *>(state)-0x9F0;
            timing.tag(performance_capture::EventKind::camera_query,reinterpret_cast<std::uintptr_t>(camera),
                ledge_follow::field<std::uint32_t>(camera,0x894));
        }
        if(self.ready()&&self.reduce_aim_bob_.load()&&
            (caller==self.base_+0x798362||caller==self.base_+0x799517||caller==self.base_+0x79F43F))
        {
            // All three verified callers pass the current Zoom controller's
            // embedded +9F0 sway state. Keep the incoming position/quaternion,
            // exactly as the native no-sway branch does. Input, collision and
            // recoil are processed outside this procedural oscillation stage.
            const auto *camera=static_cast<const std::byte *>(state)-0x9F0;
            std::uintptr_t type=0;std::uint32_t id=0,index=1;
            std::memcpy(&type,camera,8);std::memcpy(&id,camera+0x894,4);std::memcpy(&index,camera+0x128,4);
            if(type==self.base_+zoom_vtable&&index==0&&standing_aim(id)&&
               camera_outfit::allows_custom_camera(camera,self.base_,self.use_original_for_other_outfits_.load()))
            {
                const float weight=self.custom_weight_.load(std::memory_order_relaxed);
                if(weight>=1)
                {
                    std::memmove(out,input,32);
                    self.sway_bypasses_.fetch_add(1,std::memory_order_relaxed);
                    return out;
                }
                // Let native sway advance even during a blend; never freeze its
                // phase or feed a modified pose back into the native accumulator.
                alignas(16) std::array<float,8> desired{};
                std::memcpy(desired.data(),input,32);
                auto *result=self.original_sway_(state,out,input,time,player);
                if(weight>0&&result==out)
                {
                    auto *actual=static_cast<float *>(out);
                    camera_switch::blend_point(desired.data(),actual,weight);
                    using free_camera::Quaternion;
                    Quaternion a{actual[4],actual[5],actual[6],actual[7]},b{desired[4],desired[5],desired[6],desired[7]};
                    if(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w<0)b={-b.x,-b.y,-b.z,-b.w};
                    const auto q=free_camera::normalized(Quaternion{a.x+(b.x-a.x)*weight,a.y+(b.y-a.y)*weight,a.z+(b.z-a.z)*weight,a.w+(b.w-a.w)*weight});
                    desired[4]=q.x;desired[5]=q.y;desired[6]=q.z;desired[7]=q.w;
                    std::memcpy(out,desired.data(),32);
                }
                return result;
            }
        }
        auto *result=self.original_sway_(state,out,input,time,player);
        // Do not reframe here: +799517 belongs to Zoom's feedback path, not
        // its displayed pose. Runtime owns the earlier render-input adapter.
        return result;
    }
    static __declspec(noinline) std::uintptr_t copy_zoom_settings(void *destination,const void *source)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_zoom_settings);
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        auto *self=instance_.load();
        const auto result=self->original_zoom_copy_(destination,source);
        // Only these native callers copy into a live Zoom controller's +8A0.
        // Other users of the shared copier (including cached original records)
        // remain byte-identical. These are native-owned buffers, not stale IDs.
        if(!self->ready()||!self->aim_enabled_.load()||
            (caller!=self->base_+0x795512&&caller!=self->base_+0x79C1A6))return result;
        auto *camera=static_cast<std::byte *>(destination)-0x8A0;
        std::uintptr_t type=0;std::uint32_t id=0,player=1;
        std::memcpy(&type,camera,8);std::memcpy(&id,camera+0x894,4);std::memcpy(&player,camera+0x128,4);
        if(type==self->base_+zoom_vtable&&player==0&&standing_aim(id)&&
           camera_outfit::allows_custom_camera(camera,self->base_,self->use_original_for_other_outfits_.load()))
        {
            auto *record=static_cast<std::byte *>(destination);
            const std::array<float,3> native{scalar(record,0),scalar(record,4),scalar(record,8)};
            if(self->aim_enabled_.load()&&apply_aim_offset(record))
                camera_switch::blend_point(reinterpret_cast<float *>(record),native.data(),self->custom_weight_.load(std::memory_order_relaxed));
        }
        return result;
    }
};
}
