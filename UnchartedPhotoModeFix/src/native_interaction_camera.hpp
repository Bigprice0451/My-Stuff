#pragma once
#include <Windows.h>
#include <atomic>
#include <mutex>
#include <MinHook.h>
#include "interaction_camera.hpp"
#include "compact_interaction_camera.hpp"
#include "free_camera_math.hpp"
#include "performance_capture.hpp"
#include "camera_switch.hpp"
#include "cutscene_follow_camera.hpp"

namespace interaction_camera
{
class Runtime
{
public:
    void initialize(std::uintptr_t base) noexcept
    {
        // An unsupported optional reader must never disable the existing seven
        // action-camera hooks. The optional animated detour is isolated below.
        const auto check=[base]<std::size_t N>(std::uintptr_t rva,const std::array<std::uint8_t,N> &bytes){
            std::array<std::uint8_t,N> actual{};
            return read(base+rva,actual.data(),actual.size())&&actual==bytes;};
        if(!check(0,std::array<std::uint8_t,2>{0x4D,0x5A}))return;
        if(!check(0x189EAA4,std::array<std::uint8_t,6>{0x8B,0x97,0,5,0,0})||
           !check(0x189EAC6,std::array<std::uint8_t,7>{0x48,0x8B,0x87,0xF8,4,0,0})||
           !check(0x1AB6C63,std::array<std::uint8_t,5>{0x44,0x0F,0xB7,0x41,0x12})||
           !check(0x1AB6CC9,std::array<std::uint8_t,8>{0x48,0x8B,2,0x48,0x8B,0x74,0xC8,0xF8})||
           !check(0x18B46B6,std::array<std::uint8_t,7>{0x44,0x8B,0x81,0x18,1,0,0})||
           !check(0x1E8D731,std::array<std::uint8_t,7>{0x4D,0x8B,0x9F,0xC0,0,0,0}))return;
        LARGE_INTEGER frequency{};
        if(!QueryPerformanceFrequency(&frequency)||frequency.QuadPart<=0)return;
        base_=base;frequency_=static_cast<double>(frequency.QuadPart);ready_.store(true,std::memory_order_release);
        instance_.store(this,std::memory_order_release);
        // Optional cinematic input adapter: the native function still consumes
        // the pose and performs its ordinary camera constraints afterwards.
        std::uintptr_t method=0;
        if(!read(base+0x2981C98+0x2A8,&method,8)||method!=base+animated_rva||
           !check(animated_rva,std::array<std::uint8_t,16>{0x40,0x55,0x57,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xEC,0xF0,4,0,0})||
           !check(0x1C141F8,std::array<std::uint8_t,18>{0xC5,0xF8,0x10,0,0xC5,0xF8,0x11,2,0xC5,0xF8,0x10,0x48,0x10,0xC5,0xF8,0x11,0x4A,0x10}))return;
        auto *target=reinterpret_cast<void *>(base+animated_rva);
        if(MH_CreateHook(target,reinterpret_cast<void *>(&animated_pose),reinterpret_cast<void **>(&original_animated_))!=MH_OK)return;
        instance_.store(this,std::memory_order_release);
        if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);original_animated_=nullptr;return;}
        animated_ready_.store(true,std::memory_order_release);
    }
    bool ready() const noexcept{return ready_.load(std::memory_order_acquire);}
    bool animated_ready() const noexcept{return animated_ready_.load(std::memory_order_acquire);}
    void request(bool levers,Side side,bool map=false,bool phone=false) noexcept
    {levers_.store(levers,std::memory_order_relaxed);side_.store(side,std::memory_order_relaxed);map_.store(map,std::memory_order_relaxed);phone_.store(phone,std::memory_order_relaxed);}
    void request_cutscene_hold(float weight) noexcept {cutscene_weight_.store(weight,std::memory_order_relaxed);}
    void request_weight(float weight) noexcept {custom_weight_.store(weight,std::memory_order_relaxed);}
    template<class Reference>
    void adjust_focus(void *camera,void *output,const void *back,bool other_action,Reference reference) noexcept
    {
        if(!ready()||!camera||!output)return;
        std::lock_guard guard(focus_mutex_);
        auto &slots=focus_slots_;
        // Map writing uses compact curves with the native body focus untouched.
        const bool phone=phone_.load(std::memory_order_relaxed);
        if(!phone&&std::none_of(slots.entries.begin(),slots.entries.end(),[](const FocusLocal &x){return x.shift.active();}))return;
        const auto at=reinterpret_cast<std::uintptr_t>(camera);
        std::uintptr_t type=0;std::uint32_t index=0,generation=0;
        std::memcpy(&type,camera,8);std::memcpy(&index,reinterpret_cast<const void *>(at+0x128),4);
        std::memcpy(&generation,reinterpret_cast<const void *>(at+0xBC),4);
        if(type!=base_+0x298E820||index!=0||!generation)return;
        // The native collision/inverse helper at 781AFB deliberately calls
        // +2F8 with a null direction. It still needs the same translated focus
        // as the displayed camera. Use the controller's existing pan basis.
        if(!back)back=reinterpret_cast<const void *>(at+0x330);
        LARGE_INTEGER tick{};if(!QueryPerformanceCounter(&tick))return;
        const double now=tick.QuadPart/frequency_;
        auto *chosen=&*std::min_element(slots.entries.begin(),slots.entries.end(),[](const FocusLocal &a,const FocusLocal &b){return a.touched<b.touched;});
        const auto key=identity(camera);
        for(auto &slot:slots.entries)if(slot.key==key){chosen=&slot;break;}
        auto &local=*chosen;
        if(local.key!=key||now-local.touched>.30)
        {local={};local.key=key;}
        local.touched=now;
        if(other_action){local.shift.reset();return;}
        alignas(16) Vector direction{},focus{};
        std::memcpy(direction.data(),back,sizeof(direction));std::memcpy(focus.data(),output,sizeof(focus));
        if(now-local.last_scan>=.004)
        {
            local.last_scan=now;
            Observation observed{};std::size_t bytes=0;
            auto reader=[&bytes](std::uintptr_t address,void *to,std::size_t size){bytes+=size;return bytes<=16384&&read(address,to,size);};
            if(!observe(reader,base_,observed,false,phone)||!observed.player){local.shift.reset();return;}
            std::uintptr_t handle=0,owner=0;std::uint32_t owner_generation=0;
            if(!field(reader,at,0x108,handle)||!field(reader,at,0x110,owner_generation)||
                !field(reader,handle,8,owner)||owner!=observed.player||owner_generation!=observed.generation)
            {local.shift.reset();return;}
            // Let the approach turn settle before calibrating the phone shot;
            // release before the phone-lowering animation finishes.
            const bool requested=phone&&observed.kind==Kind::phone_photo&&observed.phase>=.12f&&observed.phase<.86f;
            alignas(16) Vector baseline{};
            if(local.shift.needs_reference(observed,requested)&&!reference(baseline))
            {local.shift.reset();return;}
            local.shift.update(observed,requested,now,direction,baseline);
        }
        if(local.shift.apply(focus,direction))
        {
            camera_switch::blend_point(focus.data(),static_cast<const float *>(output),custom_weight_.load(std::memory_order_relaxed));
            std::memcpy(output,focus.data(),sizeof(focus));
        }
    }
    template<class Reference>
    void adjust_compact(void *camera,void *output,const void *focus,const void *back,bool other_action,Reference reference) noexcept
    {
        if(!ready()||!camera||!output||!focus||!back)return;
        std::lock_guard guard(compact_mutex_);
        const bool map=map_.load(std::memory_order_relaxed);
        if(!map&&std::none_of(compact_slots_.begin(),compact_slots_.end(),[](const CompactLocal &x){return x.orbit.active();}))return;
        const auto at=reinterpret_cast<std::uintptr_t>(camera);
        const auto key=identity(camera);
        std::uint32_t index=0;std::memcpy(&index,reinterpret_cast<const void *>(at+0x128),4);
        if(key.type!=base_+0x298E820||!key.generation||index)return;
        LARGE_INTEGER tick{};if(!QueryPerformanceCounter(&tick))return;
        const double now=tick.QuadPart/frequency_;
        auto *chosen=&*std::min_element(compact_slots_.begin(),compact_slots_.end(),[](const CompactLocal &a,const CompactLocal &b){return a.touched<b.touched;});
        for(auto &slot:compact_slots_)if(slot.key==key){chosen=&slot;break;}
        auto &local=*chosen;
        if(local.key!=key||now-local.touched>.30){local={};local.key=key;}
        local.touched=now;
        if(other_action){local.orbit.reset();return;}
        Vector point{},anchor{},direction{};
        std::memcpy(point.data(),output,sizeof(point));std::memcpy(anchor.data(),focus,sizeof(anchor));std::memcpy(direction.data(),back,sizeof(direction));
        if(now-local.last_scan>=.004)
        {
            local.last_scan=now;
            Observation value{};std::size_t bytes=0;
            auto reader=[&bytes](std::uintptr_t address,void *to,std::size_t size){bytes+=size;return bytes<=16384&&read(address,to,size);};
            if(!observe(reader,base_,value,map)||!value.player){local.orbit.reset();return;}
            std::uintptr_t owner=0;
            if(key.owner!=value.player_handle||key.owner_generation!=value.generation||
                !field(reader,key.owner,8,owner)||owner!=value.player){local.orbit.reset();return;}
            const bool requested=map&&value.kind==Kind::map_writing;
            Framing baseline{};
            if(local.orbit.needs_reference(value,requested)&&!reference(baseline)){local.orbit.reset();return;}
            Vector entry_direction{};std::memcpy(entry_direction.data(),reinterpret_cast<const void *>(at+0x330),sizeof(entry_direction));
            local.orbit.update(value,requested,now,anchor,entry_direction,baseline);
        }
        if(local.orbit.apply(point,anchor,direction))
        {
            camera_switch::blend_point(point.data(),static_cast<const float *>(output),custom_weight_.load(std::memory_order_relaxed));
            std::memcpy(output,point.data(),sizeof(point));
        }
    }
    template<class Reference>
    void adjust(bool eye,void *camera,void *output,const void *focus,const void *back,bool other_action,Reference reference) noexcept
    {
        const bool levers=levers_.load(std::memory_order_relaxed);
        if(!ready()||!camera||!output||!focus||!back)return;
        std::lock_guard guard(curve_mutex_);
        auto &locals=curve_slots_;
        if(!levers&&std::none_of(locals.entries.begin(),locals.entries.end(),[](const Local &x){return x.pending;}))return;
        std::uintptr_t type=0;std::memcpy(&type,camera,8);
        std::uint32_t player_index=0;std::memcpy(&player_index,static_cast<const std::byte *>(camera)+0x128,4);
        // Strafe's outputs flow into its existing collision checks. Animated
        // cutscene cameras and the working ledge/aiming cameras are untouched.
        if(other_action||player_index!=0||type!=base_+0x298E820)return;
        LARGE_INTEGER tick{};if(!QueryPerformanceCounter(&tick))return;
        const double now=tick.QuadPart/frequency_;
        std::uint32_t generation=0;std::memcpy(&generation,static_cast<const std::byte *>(camera)+0xBC,4);
        if(!generation)return;
        auto *selected=&*std::min_element(locals.entries.begin(),locals.entries.end(),[](const Local &a,const Local &b){return a.touched<b.touched;});
        const auto at=reinterpret_cast<std::uintptr_t>(camera);
        const auto key=identity(camera);
        for(auto &entry:locals.entries)if(entry.key==key){selected=&entry;break;}
        auto &local=*selected;
        if(local.key!=key||now-local.touched>.30)
        {local={};local.key=key;}
        local.touched=now;
        Vector direction{};std::memcpy(direction.data(),back,sizeof(direction));
        if(now-local.last_scan>=.004)
        {
            // Cache failures as well: an inverse-arc solve can invoke this
            // callback many times while an animation owner is being replaced.
            local.last_scan=now;
            Observation observation{};
            std::size_t bytes=0;
            auto reader=[&bytes](std::uintptr_t at,void *to,std::size_t size){
                bytes+=size;return bytes<=16384&&read(at,to,size);};
            if(!observe(reader,base_,observation,false)){local.blend.reset();local.pending=false;return;}
            std::uintptr_t handle=0,owner=0;std::uint32_t owner_generation=0;
            if(observation.player&&(!field(reader,at,0x108,handle)||!field(reader,at,0x110,owner_generation)||
                !field(reader,handle,8,owner)||owner!=observation.player||owner_generation!=observation.generation))
            {local.blend.reset();local.pending=false;return;}
            if(observation.kind==Kind::outdoor_lever)observation.kind=Kind::none;
            float current_arc=0;std::memcpy(&current_arc,static_cast<const std::byte *>(camera)+0x500,4);
            const bool requested=observation.kind==Kind::lever&&levers;
            local.blend.update(observation,requested,side_.load(std::memory_order_relaxed),now,direction,current_arc);
            local.pending=local.blend.weight()>0||observation.kind!=Kind::none;
        }
        if(!local.blend.active())return;
        Vector value{},anchor{},baseline{};std::memcpy(value.data(),output,sizeof(value));std::memcpy(anchor.data(),focus,sizeof(anchor));
        // The engine also evaluates hypothetical arcs while solving collision.
        // Always normalize against the entry arc, never whichever candidate
        // happens to invoke this callback first.
        reference(local.blend.entry_arc(),baseline);
        if(local.blend.adjust(eye,value,baseline,anchor,direction))
        {
            camera_switch::blend_point(value.data(),static_cast<const float *>(output),custom_weight_.load(std::memory_order_relaxed));
            std::memcpy(output,value.data(),sizeof(value));
        }
    }
private:
    using Animated=void *(*)(void *,void *,void *,void *,const void *,bool);
    static constexpr std::uintptr_t animated_rva=0x1C141C0;
    inline static std::atomic<Runtime *> instance_{nullptr};
    Animated original_animated_=nullptr;
    std::atomic<bool> animated_ready_{false};
    static void *animated_pose(void *camera,void *output,void *lens,void *frame,const void *input,bool reset)
    {
        performance_capture::Scope timing(performance_capture::Site::camera_interaction_pose);
        auto &self=*instance_.load(std::memory_order_acquire);
        alignas(16) std::array<float,8> pose{};
        const void *selected=input;
        if(self.animated_ready()&&camera&&input&&output)
        {
            std::memcpy(pose.data(),input,sizeof(pose));
            const float hold=self.cutscene_weight_.load(std::memory_order_relaxed);
            bool followed=false;
            if(hold>0)
            {
                std::array<float,8> desired{};auto reader=read;
                if(cutscene_follow_camera::pose(reader,self.base_,desired))
                {
                    using namespace free_camera;
                    Quaternion a{pose[4],pose[5],pose[6],pose[7]},b{desired[4],desired[5],desired[6],desired[7]};
                    const float norm=a.x*a.x+a.y*a.y+a.z*a.z+a.w*a.w;
                    if(std::isfinite(norm)&&norm>.8f&&norm<1.2f)
                    {
                        if(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w<0)b={-b.x,-b.y,-b.z,-b.w};
                        const auto q=normalized(Quaternion{a.x+(b.x-a.x)*hold,a.y+(b.y-a.y)*hold,a.z+(b.z-a.z)*hold,a.w+(b.w-a.w)*hold});
                        camera_switch::blend_point(desired.data(),pose.data(),hold);
                        desired[4]=q.x;desired[5]=q.y;desired[6]=q.z;desired[7]=q.w;
                        pose=desired;followed=true;
                    }
                }
            }
            if(followed||self.adjust_pose(camera,pose))selected=pose.data();
        }
        return self.original_animated_(camera,output,lens,frame,selected,reset);
    }
    bool adjust_pose(void *camera,std::array<float,8> &pose) noexcept
    {
        using namespace free_camera;
        std::lock_guard guard(pose_mutex_);
        auto &slots=pose_slots_;
        const bool enabled=levers_.load(std::memory_order_relaxed);
        const auto at=reinterpret_cast<std::uintptr_t>(camera);
        std::uintptr_t type=0;std::memcpy(&type,camera,8);
        if(type!=base_+0x2981C98)return false;
        std::uint32_t index=0,generation=0;
        std::memcpy(&index,reinterpret_cast<const void *>(at+0x128),4);
        std::memcpy(&generation,reinterpret_cast<const void *>(at+0xBC),4);
        if(index!=0||!generation)return false;
        LARGE_INTEGER tick{};if(!QueryPerformanceCounter(&tick))return false;
        const double now=tick.QuadPart/frequency_;
        PoseLocal *selected=nullptr;
        const auto key=identity(camera);
        for(auto &slot:slots.entries)if(slot.key==key){selected=&slot;break;}
        if(!selected)
        {
            if(!enabled)return false;
            selected=&*std::min_element(slots.entries.begin(),slots.entries.end(),[](const PoseLocal &a,const PoseLocal &b){return a.touched<b.touched;});
            *selected={};selected->key=key;
        }
        auto &state=*selected;
        // Blended cinematic contributors each keep their own entry progress.
        // An inactive/recycled camera cannot inherit a previous interaction.
        if(now-state.touched>.30)state.blend.reset();
        state.touched=now;
        if(!enabled&&!state.blend.active())return false;
        Observation value{};std::size_t bytes=0;
        auto reader=[&bytes](std::uintptr_t address,void *to,std::size_t size){bytes+=size;return bytes<=16384&&read(address,to,size);};
        if(!observe(reader,base_,value,false)){state.blend.reset();return false;}
        if(!value.player){state.blend.reset();return false;} // Photo Mode owns its camera.
        std::uintptr_t owner=0,handle=0;std::uint32_t owner_generation=0;
        if(!field(reader,at,0x108,handle)||!field(reader,at,0x110,owner_generation)||
           !field(reader,handle,8,owner)||owner!=value.player||owner_generation!=value.generation){state.blend.reset();return false;}
        if(value.kind!=Kind::outdoor_lever)value.kind=Kind::none;
        else state.phase_weight=outdoor_phase_weight(value.phase);
        for(float x:pose)if(!std::isfinite(x))return false;
        Quaternion native{pose[4],pose[5],pose[6],pose[7]};
        const float norm=native.x*native.x+native.y*native.y+native.z*native.z+native.w*native.w;
        if(norm<.8f||norm>1.2f)return false;
        const auto forward=camera_forward(native);
        state.blend.update(value,enabled,Side::chloe_left,now,{-forward.x,0,-forward.z,0});
        if(!state.blend.active())return false;
        const auto profile=framing(Kind::outdoor_lever,Side::chloe_left);
        const auto &root=value.root;
        auto world=[&](const Vector &p){return Vec3{root[12]+p[0]*root[0]+p[2]*root[8],root[13]+p[1],root[14]+p[0]*root[2]+p[2]*root[10]};};
        auto eye=world(profile.eye);const auto target=world(profile.target);
        const auto direction=normalized(Vec3{target.x-eye.x,target.y-eye.y,target.z-eye.z});
        auto desired=multiply(from_axis_angle({0,1,0},std::atan2(direction.x,direction.z)),
            from_axis_angle({1,0,0},-std::asin(std::clamp(direction.y,-1.f,1.f))));
        if(native.x*desired.x+native.y*desired.y+native.z*desired.z+native.w*desired.w<0)
            desired={-desired.x,-desired.y,-desired.z,-desired.w};
        const float amount=state.blend.amount()*state.phase_weight*custom_weight_.load(std::memory_order_relaxed);
        const auto rotation=normalized(Quaternion{native.x+(desired.x-native.x)*amount,native.y+(desired.y-native.y)*amount,
            native.z+(desired.z-native.z)*amount,native.w+(desired.w-native.w)*amount});
        pose[0]+=(eye.x-pose[0])*amount;pose[1]+=(eye.y-pose[1])*amount;pose[2]+=(eye.z-pose[2])*amount;
        pose[4]=rotation.x;pose[5]=rotation.y;pose[6]=rotation.z;pose[7]=rotation.w;
        return amount>0;
    }
    // The managed heap relocates live controllers (63ca8d, 5.159/5.718/5.984s).
    // Address is not identity. Generation, type, settings and the stable owner
    // handle separate contributors and reject recycled objects at a reused address.
    struct Identity
    {
        std::uintptr_t type=0,owner=0;
        std::uint32_t generation=0,owner_generation=0,settings=0;
        bool operator==(const Identity &)const=default;
    };
    static Identity identity(const void *camera) noexcept
    {
        Identity key{};const auto *p=static_cast<const std::byte *>(camera);
        std::memcpy(&key.type,p,8);std::memcpy(&key.generation,p+0xBC,4);
        std::memcpy(&key.owner,p+0x108,8);std::memcpy(&key.owner_generation,p+0x110,4);
        std::memcpy(&key.settings,p+0x11C,4);return key;
    }
    struct Local {Blend blend{};Identity key{};double last_scan=0,touched=0;bool pending=false;};
    struct FocusLocal {FocusShift shift{};Identity key{};double last_scan=0,touched=0;};
    struct CompactLocal {CompactOrbit orbit{};Identity key{};double last_scan=0,touched=0;};
    struct PoseLocal {Blend blend{};Identity key{};double touched=0;float phase_weight=1;};
    // The engine schedules camera jobs on its worker pool. A transition belongs
    // to a controller/generation, never to the worker which last evaluated it.
    // TLS caused late workers to recalibrate and alternate unmodified/shifted
    // views. Locks cover bounded local state/read-only observations; the outer
    // native animation/collision call is never made with a lock held. Reference
    // callbacks use only the unhooked, side-effect-free native eye/target curves.
    struct {std::array<FocusLocal,4> entries{};} focus_slots_;
    struct {std::array<Local,4> entries{};} curve_slots_;
    struct {std::array<PoseLocal,4> entries{};} pose_slots_;
    std::array<CompactLocal,4> compact_slots_{};
    std::mutex compact_mutex_;
    std::mutex focus_mutex_,curve_mutex_,pose_mutex_;
    static bool read(std::uintptr_t at,void *to,std::size_t size) noexcept
    {
        if(at<0x10000||at>=0x7FFFFFFFFFFF||!size||size>8192)return false;
        SIZE_T got=0;
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void *>(at),to,size,&got)&&got==size;
    }
    std::uintptr_t base_=0;double frequency_=1;
    std::atomic<bool> ready_{false},levers_{false},map_{false},phone_{false};
    std::atomic<Side> side_{Side::automatic};
    std::atomic<float> custom_weight_{1},cutscene_weight_{0};
};
} // namespace interaction_camera
