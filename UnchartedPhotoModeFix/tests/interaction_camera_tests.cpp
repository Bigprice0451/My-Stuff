#include <Windows.h>
#include <MinHook.h>
#include <array>
#include <vector>
#include <fstream>
#include <iterator>
#include <iostream>
#include <cstdlib>
#include <thread>
static bool simulated_clock=false;
static double simulated_seconds=0;
static BOOL WINAPI test_counter(LARGE_INTEGER *counter)
{
    if(!simulated_clock)return QueryPerformanceCounter(counter);
    LARGE_INTEGER frequency{};QueryPerformanceFrequency(&frequency);
    counter->QuadPart=static_cast<LONGLONG>(simulated_seconds*frequency.QuadPart);return TRUE;
}
#define QueryPerformanceCounter test_counter
#include "../src/native_interaction_camera.hpp"
#undef QueryPerformanceCounter
#include "../src/aim_camera_profile.hpp"
#include "interaction_curve_fixture.hpp"
#include "compact_interaction_fixture.hpp"
#include "pickup_state_fixture.hpp"
#include "framing_reference_fixture.hpp"
#include "phone_framing_fixture.hpp"
using namespace interaction_camera;
using Animated=void *(*)(void *,void *,void *,void *,const void *,bool);
static Animated callback=nullptr;
static unsigned checks=0,native_calls=0;
static bool fixture_context(void *){return false;}
#ifndef INTERACTION_REAL_RELAY
static bool fail_hook=false;
static void *retired_inspection_target=nullptr;
#endif
static void require(bool condition,const char *message)
{++checks;if(!condition){std::cerr<<message<<'\n';std::exit(1);}}
static void close(float a,float b,float error,const char *message)
{require(std::isfinite(a)&&std::abs(a-b)<error,message);}
static void *native(void *,void *out,void *lens,void *frame,const void *in,bool reset)
{require(lens==reinterpret_cast<void *>(0x1234)&&frame==reinterpret_cast<void *>(0x5678)&&reset,"animated ABI arguments");++native_calls;std::memcpy(out,in,32);return out;}
#ifndef INTERACTION_REAL_RELAY
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID target,LPVOID replacement,LPVOID *original)
{
    require(target!=retired_inspection_target,"retired inspection hook was installed");
    if(fail_hook)return MH_ERROR_MEMORY_ALLOC;
    callback=reinterpret_cast<Animated>(replacement);*original=reinterpret_cast<void *>(&native);
    return MH_OK;
}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID){return MH_OK;}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID){return MH_OK;}
#endif
template<class T> static void put(std::uintptr_t address,std::size_t offset,T value)
{std::memcpy(reinterpret_cast<void *>(address+offset),&value,sizeof(value));}
struct Block
{alignas(16) std::array<std::byte,0x1000> bytes{};std::uintptr_t at() const{return reinterpret_cast<std::uintptr_t>(bytes.data());}};
static void copy_native(const std::vector<char> &file,std::uintptr_t base,unsigned rva,unsigned length)
{
    auto *dos=reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data());
    auto *nt=reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data()+dos->e_lfanew);
    auto *section=IMAGE_FIRST_SECTION(nt);
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i,++section)
        if(rva>=section->VirtualAddress&&rva-section->VirtualAddress+length<=section->SizeOfRawData)
        {const auto offset=section->PointerToRawData+rva-section->VirtualAddress;require(offset+length<=file.size(),"native fixture range");std::memcpy(reinterpret_cast<void *>(base+rva),file.data()+offset,length);return;}
    require(false,"missing native section");
}
int main(int argc,char **argv)
{
    require(argc==3,"scenario and game executable required");
    const std::string scenario=argv[1];
    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x7047000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    require(base!=0,"test image allocation");
    std::ifstream input(argv[2],std::ios::binary);const std::vector<char> file{std::istreambuf_iterator<char>(input),{}};
    require(file.size()>1024,"game fixture exists");
    put(base,0,std::uint16_t{0x5A4D});
    for(auto rva:{0x189EAA4u,0x189EAC6u,0x1AB6C63u,0x1AB6CC9u,0x18B46B6u,0x1E8D731u,0x1C141C0u,0x1C141F8u,0x799512u,0x79952Au,0x799558u,0x79F260u,0x7993ABu})copy_native(file,base,rva,32);
    put(base,0x2981C98+0x2A8,base+0x1C141C0);
    if(scenario=="bad-layout")put(base,0x189EAA4,std::uint8_t{0xCC});
    if(scenario=="bad-animated")put(base,0x1C141C0,std::uint8_t{0xCC});
    if(scenario=="retired-inspection-layout")put(base,0x79F260,std::uint8_t{0xCC});
    std::array<std::byte,32> native_inspection_code{};
    std::memcpy(native_inspection_code.data(),reinterpret_cast<void *>(base+0x79F260),native_inspection_code.size());
#ifdef INTERACTION_REAL_RELAY
    require(MH_Initialize()==MH_OK,"real MinHook initialized");
    // Execute the exact native prologue through a real MinHook trampoline,
    // unwind its frame, then tail-call the fixture with all six ABI arguments.
    const std::array<std::uint8_t,27> tail{0x48,0xB8,0,0,0,0,0,0,0,0,0x48,0x81,0xC4,0xF0,4,0,0,0x41,0x5F,0x41,0x5E,0x41,0x5D,0x5F,0x5D,0xFF,0xE0};
    std::memcpy(reinterpret_cast<void *>(base+0x1C141C0+16),tail.data(),tail.size());
    put(base,0x1C141C0+18,reinterpret_cast<std::uintptr_t>(&native));
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(base+0x1C141C0),64);
#else
    fail_hook=scenario=="hook-failure";
    retired_inspection_target=reinterpret_cast<void *>(base+0x79F260);
#endif
    Runtime runtime;runtime.initialize(base);
    require(std::memcmp(native_inspection_code.data(),reinterpret_cast<void *>(base+0x79F260),native_inspection_code.size())==0,"retired inspection native entry changed");
#ifdef INTERACTION_REAL_RELAY
    callback=reinterpret_cast<Animated>(base+0x1C141C0);
#endif
    if(scenario=="bad-layout"){require(!runtime.ready(),"bad reader layout fails safely");return 0;}
    require(runtime.ready(),"exact native reader is ready");
    if(scenario=="retired-inspection-layout"){require(runtime.animated_ready(),"retired inspection signature disabled lever camera");return 0;}
    if(scenario!="normal"){require(!runtime.animated_ready(),"optional animated failure isolated");return 0;}
    require(runtime.animated_ready()&&callback,"animated hook prepared");
    Block indirect,player,animation,data,machine,current,descriptor,table,layer,groups,group,instances,instance,camera,second_instance,second_camera;
    put(base,0x3EEBE80,indirect.at());put(base,0x3EEBE88,7u);put(indirect.at(),8,player.at());
    put(player.at(),0,base+0x2A4BFE8);put(player.at(),0xBC,7u);put(player.at(),0x170,0x3F334972u);
    put(player.at(),0x1A0,animation.at());put(animation.at(),0x20,data.at());
    std::array<float,16> root{1,0,0,0,0,1,0,0,0,0,1,0,12,3,24,1};put(data.at(),0x1C0,root);
    put(player.at(),0xC0,machine.at());put(machine.at(),0,current.at());put(current.at(),0x10,descriptor.at());put(descriptor.at(),0x18,0x25D76468u);
    put(animation.at(),0x28,1u);put(animation.at(),0x2C,1u);put(animation.at(),0x30,table.at());
    put(table.at(),0,0x7339D08Cu);put(table.at(),8,layer.at());put(table.at(),20,std::uint8_t{1});
    put(layer.at(),0,base+0x2B0ABB0);put(layer.at(),0x4F8,groups.at());put(layer.at(),0x500,1u);put(groups.at(),0,group.at());
    put(group.at(),0,instances.at());put(group.at(),0x12,std::uint16_t{1});put(instances.at(),0,instance.at());
    put(instance.at(),0,base+0x2B0C730);put(instance.at(),0x118,0x807B0362u);put(instance.at(),0x168,.25f);
    auto read=[](std::uintptr_t at,void *to,std::size_t size){SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(at),to,size,&got)&&got==size;};
    Observation observed{};require(observe(read,base,observed)&&observed.kind==Kind::lever,"real nested lever identity");
    put(descriptor.at(),0x18,0xE1939F43u);require(observe(read,base,observed)&&observed.kind==Kind::none,"outgoing lever blend cannot hold movement");
    put(table.at(),0,0x66B82091u);put(instance.at(),0x118,0xF252D9F9u);
    require(observe(read,base,observed)&&observed.kind==Kind::map_writing,"recorded map gesture during Move");
    require(observe(read,base,observed,false)&&observed.kind==Kind::none,"map option independently disabled");
    put(table.at(),0,0x7339D08Cu);
    require(observe(read,base,observed)&&observed.kind==Kind::none,"map clip on wrong layer ignored");
    require(observe(read,base,observed,true)&&observed.kind==Kind::none,"base layer cannot select map framing");
    put(instance.at(),0x118,0xC4D7566Bu);
    require(observe(read,base,observed,true)&&observed.kind==Kind::none,"retired crouch locomotion retains native view");
    put(second_instance.at(),0,base+0x2B0C730);put(second_instance.at(),0x118,0x6CCD7B5Au);
    put(instances.at(),8,second_instance.at());put(group.at(),0x12,std::uint16_t{2});
    require(observe(read,base,observed,true)&&observed.kind==Kind::none,"coin interaction overrides a lingering crouch clip");
    put(group.at(),0x12,std::uint16_t{1});
    put(descriptor.at(),0x18,0xA92FAAF1u);
    require(observe(read,base,observed,true,true)&&observed.kind==Kind::none,"retired inspection state retains native view");
    require(observe(read,base,observed,true)&&observed.kind==Kind::none,"map cannot override Inspect");
    put(instance.at(),0x118,0x807B0362u);
    put(descriptor.at(),0x18,0x25D76468u);put(group.at(),0x12,std::uint16_t{65535});require(!observe(read,base,observed),"bounded corrupt instance list");put(group.at(),0x12,std::uint16_t{1});
    put(player.at(),0xBC,8u);require(!observe(read,base,observed),"stale player rejected");put(player.at(),0xBC,7u);
    require(observe(read,base,observed),"restored player");
    auto invalid_root=root;invalid_root[0]=0;put(data.at(),0x1C0,invalid_root);
    require(!observe(read,base,observed),"partial root transform rejected");put(data.at(),0x1C0,root);
    require(observe(read,base,observed),"restored root");
    put(second_instance.at(),0,base+0x2B0C730);put(second_instance.at(),0x118,0x187AE500u);
    put(instance.at(),0x118,0x778714AAu);put(group.at(),0x12,std::uint16_t{2});
    for(bool reversed:{false,true})
    {
        put(instances.at(),0,reversed?second_instance.at():instance.at());put(instances.at(),8,reversed?instance.at():second_instance.at());
        require(observe(read,base,observed)&&observed.kind==Kind::none,"completed shot wins in either blend order");
    }
    put(instances.at(),0,instance.at());put(group.at(),0x12,std::uint16_t{1});put(instance.at(),0x118,0x807B0362u);
    require(observe(read,base,observed),"restored lever");
    put(instance.at(),0x118,0x5220C894u);
    require(observe(read,base,observed,false,true)&&observed.kind==Kind::phone_photo,"phone-photo base animation recognized");
    require(observe(read,base,observed,false,false)&&observed.kind==Kind::none,"phone-photo toggle remains independent");
    put(descriptor.at(),0x18,0xAB4D428Cu);
    require(observe(read,base,observed,false,true)&&observed.kind==Kind::none,"journal cannot trigger phone framing");
    put(instance.at(),0x118,0x807B0362u);put(descriptor.at(),0x18,0x25D76468u);
    require(observe(read,base,observed),"restored lever after phone guards");
    for(int fps:{30,60,120,144})
    {
        float previous=1.f;
        for(int n=0;n<=fps;++n)
        {
            const float phase=.76f+static_cast<float>(n)/fps*.24f;
            const float weight=outdoor_phase_weight(phase);
            require(weight>=0&&weight<=previous+.00001f,"authored handoff is bounded and monotonic");
            require(previous-weight<.14f,"no abrupt lever-release step at any tested FPS");
            if(phase>=.90f)require(weight==0.f,"native camera restored before the next authored shot");
            previous=weight;
        }
        require(std::abs(outdoor_phase_weight(.7801f)-1)<.00001f&&outdoor_phase_weight(.8999f)<.00001f,"handoff eases gently at both ends");
    }
    const Vector focus{12,4.5f,24,1},back{0,0,-1,0},native_eye{12,5,20.5f,1},native_target{11.8f,4.5f,24,1};
    // Execute the supported game's real eye/target getters and Bezier kernels.
    // Only the unrelated context query is stubbed. This covers the relative
    // geometry which the old synthetic curve tests did not exercise.
    copy_native(file,base,0x77C850,0x1C0);
    copy_native(file,base,0x2007690,0x100);
    copy_native(file,base,0x2007A30,0xB0);
    copy_native(file,base,0x2005D20,0x90);
    copy_native(file,base,0x2BE8000,0x6000);
    Block context,context_vtable,curve_descriptor;
    put(base,0x37E0258,context.at());put(context.at(),0,context_vtable.at());
    put(context_vtable.at(),0x80,reinterpret_cast<std::uintptr_t>(&fixture_context));
    using NativeEye=void *(*)(void *,void *,const void *,const void *,float,float);
    using NativeTarget=void *(*)(void *,void *,const void *,const void *,float,const void *);
    const auto game_eye=reinterpret_cast<NativeEye>(base+0x77C920);
    const auto game_target=reinterpret_cast<NativeTarget>(base+0x77C850);
    const Vector up{0,1,0,0};
    // Map collision pivots must stay at the native body anchor. The old
    // close-up reached its eye by translating that pivot several metres. Replay
    // every native arc through one similarity transform instead; then migrate
    // the live controller to new addresses as observed in capture 63ca8d.
    simulated_clock=true;
    for(unsigned recorded=0;recorded<3;++recorded)for(int fps:{30,60,120,144})
    {
        // Use all three recorded curve geometries to stress the remaining map adapter.
        const auto kind=Kind::map_writing;
        const auto &controls=recorded==0?compact_fixture::map_controls:recorded==1?compact_fixture::tunnel_controls:compact_fixture::tunnel_repeat_controls;
        std::memcpy(reinterpret_cast<void *>(camera.at()+0x3F0),controls.data(),sizeof(controls));
        put(camera.at(),0x3E0,curve_descriptor.at());put(curve_descriptor.at(),0x68,std::uint8_t{1});
        put(camera.at(),0,base+0x298E820);put(camera.at(),0x128,0u);
        put(camera.at(),0xBC,static_cast<unsigned>(4000+fps+recorded*200));
        put(camera.at(),0x108,indirect.at());put(camera.at(),0x110,7u);
        put(camera.at(),0x330,back);
        put(camera.at(),0x11C,0x402C7B27u);
        put(descriptor.at(),0x18,0xE1939F43u);
        put(table.at(),0,0x66B82091u);
        put(instance.at(),0x118,0xF252D9F9u);
        std::array<Block,6> relocated;
        for(auto &copy:relocated)copy.bytes=camera.bytes;
        unsigned calibrations=0;
        Framing reference{};
        game_eye(camera.bytes.data(),reference.eye.data(),focus.data(),back.data(),.4f,1.f);
        game_target(camera.bytes.data(),reference.target.data(),focus.data(),back.data(),.4f,up.data());
        Vector settled_eye{};
        for(int frame=0;frame<=fps*2;++frame)
        {
            simulated_seconds=4000.+fps+recorded*200+static_cast<double>(frame)/fps;
            const bool enabled=frame<=fps;
            runtime.request(false,Side::automatic,enabled);
            auto &copy=relocated[std::min(static_cast<unsigned>(frame*6/fps),5u)];
            const auto unchanged=copy.bytes;
            auto anchor=focus;
            runtime.adjust_focus(copy.bytes.data(),anchor.data(),back.data(),false,[&](Vector &out){out=reference.eye;return true;});
            require(anchor==focus,"compact camera moved native collision pivot");
            const auto calibrate=[&](Framing &out){++calibrations;out=reference;return true;};
            for(int candidate=0;candidate<=16;++candidate)
            {
                const float arc=(frame%2?16-candidate:candidate)/16.f;
                Vector eye_value{},target_value{};
                game_eye(copy.bytes.data(),eye_value.data(),focus.data(),back.data(),arc,1.f);
                game_target(copy.bytes.data(),target_value.data(),focus.data(),back.data(),arc,up.data());
                const auto original_eye=eye_value,original_target=target_value;
                auto evaluate=[&]{
                    runtime.adjust_compact(copy.bytes.data(),eye_value.data(),focus.data(),back.data(),false,calibrate);
                    runtime.adjust_compact(copy.bytes.data(),target_value.data(),focus.data(),back.data(),false,calibrate);
                };
                if(frame==fps/2&&candidate==0){std::thread worker(evaluate);worker.join();}else evaluate();
                auto repeated=original_eye;
                runtime.adjust_compact(copy.bytes.data(),repeated.data(),focus.data(),back.data(),false,calibrate);
                require(repeated==eye_value,"compact candidate query accumulated offsets");
                for(float value:eye_value)require(std::isfinite(value),"compact native candidate is finite");
                if(frame==fps*2)require(eye_value==original_eye&&target_value==original_target,"compact exit did not restore native curves");
                if(enabled&&frame>=fps/2)
                {
                    // A similarity transform preserves all relative distances
                    // by ONE scale. Separate eye/target guesses violate this.
                    const auto length=[](const Vector &a,const Vector &b){return std::hypot(std::hypot(a[0]-b[0],a[2]-b[2]),a[1]-b[1]);};
                    const auto profile=framing(kind,Side::chloe_left);
                    const float scale=length(profile.eye,profile.target)/length(reference.eye,reference.target);
                    close(length(eye_value,target_value),length(original_eye,original_target)*scale,.00002f,"candidate viewing ray lost coherent scale");
                }
            }
            auto eye_value=reference.eye,target_value=reference.target;
            runtime.adjust_compact(copy.bytes.data(),eye_value.data(),focus.data(),back.data(),false,calibrate);
            runtime.adjust_compact(copy.bytes.data(),target_value.data(),focus.data(),back.data(),false,calibrate);
            if(frame==fps/2-1)settled_eye=eye_value;
            if(enabled&&frame>=fps/2)
            {
                require(eye_value==settled_eye,"relocated controller restarted compact camera transition");
                const auto profile=framing(kind,Side::chloe_left);
                for(unsigned axis=0;axis<3;++axis)
                {
                    close(eye_value[axis],root[12+axis]+profile.eye[axis],.00002f,"compact eye missed recorded composition");
                    close(target_value[axis],root[12+axis]+profile.target[axis],.00002f,"compact target missed recorded composition");
                }
                if(frame==fps)
                {
                    for(float yaw:{-.8f,0.f,.8f,2.4f})
                    {
                        const Vector pan{std::sin(yaw),0,-std::cos(yaw),0};
                        const float delta=std::atan2(pan[0],pan[2])-std::atan2(back[0],back[2]);
                        auto expected=eye_value;
                        const float dx=eye_value[0]-focus[0],dz=eye_value[2]-focus[2];
                        expected[0]=focus[0]+std::cos(delta)*dx+std::sin(delta)*dz;
                        expected[2]=focus[2]-std::sin(delta)*dx+std::cos(delta)*dz;
                        Vector panned{};
                        game_eye(copy.bytes.data(),panned.data(),focus.data(),pan.data(),.4f,1.f);
                        runtime.adjust_compact(copy.bytes.data(),panned.data(),focus.data(),pan.data(),false,calibrate);
                        for(unsigned axis=0;axis<3;++axis)close(panned[axis],expected[axis],.00003f,"compact camera lost manual pan");
                        auto translated_focus=focus;translated_focus[0]+=2.f;
                        Vector followed{};game_eye(copy.bytes.data(),followed.data(),translated_focus.data(),pan.data(),.4f,1.f);
                        runtime.adjust_compact(copy.bytes.data(),followed.data(),translated_focus.data(),pan.data(),false,calibrate);
                        close(followed[0],panned[0]+2.f,.00003f,"compact camera did not follow body movement");
                    }
                }
            }
            require(copy.bytes==unchanged,"compact query modified native controller");
        }
        require(calibrations==1,"relocated controller recalibrated compact camera");
    }
    // Map report b1598a: entry/exit need gentler movement, but body movement,
    // collision queries and manual pan must never be low-pass filtered.
    for(int fps:{30,60,120,144})
    {
        CompactOrbit orbit;auto state=observed;state.kind=Kind::map_writing;
        const Framing reference{{12,4.8f,20,1},{12,4.6f,24,1}};
        const auto desired=framing(state.kind,Side::chloe_left).eye;
        const float displacement=root[13]+desired[1]-reference.eye[1];
        float previous=0,max_entry_speed=0,max_exit_speed=0;
        for(int n=0;n<=fps*2;++n)
        {
            const bool enabled=n<=fps;const float t=static_cast<float>(n)/fps;
            orbit.update(state,enabled,t,focus,back,reference);
            auto eye=reference.eye;orbit.apply(eye,focus,back);
            const float fraction=(eye[1]-reference.eye[1])/displacement;
            const float speed=std::abs(fraction-previous)*fps;
            if(enabled)max_entry_speed=std::max(max_entry_speed,speed);
            else max_exit_speed=std::max(max_exit_speed,speed);
            if(t>.40f&&enabled)close(fraction,1.f,.00001f,"map smoothing changed settled framing");
            previous=fraction;
        }
        require(max_entry_speed<4.f,"map entry still moves too sharply");
        require(max_exit_speed<2.9f,"map exit still moves too sharply");
        require(!orbit.active(),"map smoothing failed to release camera");
    }
    simulated_clock=false;
    put(descriptor.at(),0x18,0x25D76468u);put(table.at(),0,0x7339D08Cu);put(instance.at(),0x118,0x807B0362u);
    require(observe(read,base,observed),"lever fixture restored after compact cameras");
    for(auto kind:{Kind::phone_photo})for(int fps:{30,60,120,144})
    {
        const auto &controls=interaction_fixture::tunnel_controls;
        std::memcpy(reinterpret_cast<void *>(camera.at()+0x3F0),controls.data(),sizeof(controls));
        put(camera.at(),0x3E0,curve_descriptor.at());put(curve_descriptor.at(),0x68,std::uint8_t{1});
        auto state=observed;state.kind=kind;
        FocusShift shift;Vector reference{};
        game_eye(camera.bytes.data(),reference.data(),focus.data(),back.data(),.4f,1.f);
        for(int n=0;n<=fps*2;++n)
        {
            const bool enabled=n<=fps;
            auto value=state;if(!enabled)value.kind=Kind::none;
            // Interrupt/reappear for one frame after entry. The reference must
            // not be recaptured from a different hypothetical arc on re-entry.
            if(n==fps/2)value.kind=Kind::none;
            shift.update(value,enabled,static_cast<double>(n)/fps,back,reference);
            for(int step=0;step<=16;++step)
            {
                const float arc=step/16.f,yaw=step*.21f;
                const Vector pan{std::sin(yaw),0,-std::cos(yaw),0};
                auto anchor=focus;shift.apply(anchor,pan);
                auto repeat=focus;shift.apply(repeat,pan);require(anchor==repeat,"candidate evaluation never accumulates shift");
                Vector original_eye{},original_target{},moved_eye{},moved_target{};
                game_eye(camera.bytes.data(),original_eye.data(),focus.data(),pan.data(),arc,1.f);
                game_target(camera.bytes.data(),original_target.data(),focus.data(),pan.data(),arc,up.data());
                game_eye(camera.bytes.data(),moved_eye.data(),anchor.data(),pan.data(),arc,1.f);
                game_target(camera.bytes.data(),moved_target.data(),anchor.data(),pan.data(),arc,up.data());
                for(unsigned axis=0;axis<3;++axis)
                {
                    close(moved_eye[axis]-anchor[axis],original_eye[axis]-focus[axis],.00001f,"native eye/focus collision ray preserved");
                    close(moved_target[axis]-moved_eye[axis],original_target[axis]-original_eye[axis],.00001f,"native viewing ray preserved at every candidate arc");
                }
                if(n==fps*2)require(anchor==focus,"normal view restored exactly after release");
            }
            if(n==fps)
            {
                auto anchor=focus;shift.apply(anchor,back);Vector eye{};
                game_eye(camera.bytes.data(),eye.data(),anchor.data(),back.data(),.4f,1.f);
                const auto profile=framing(kind,Side::chloe_left);
                for(unsigned axis=0;axis<3;++axis)close(eye[axis],root[12+axis]+profile.eye[axis],.00001f,"recorded eye position reached using native curves");
                require(!shift.needs_reference(state,true),"stable active interaction retains reference");
            }
        }
        shift.update(state,true,3,back,reference);shift.update(state,true,3.1,back,reference);
        auto missing=state;missing.kind=Kind::none;shift.update(missing,false,3.11,back,reference);
        require(!shift.needs_reference(state,true),"brief clip gap cannot reset pan reference");
        state.generation++;require(shift.needs_reference(state,true),"new owner cannot inherit calibration");
        shift.update({},false,3.2,back,reference);auto anchor=focus;
        require(!shift.apply(anchor,back)&&anchor==focus,"Photo Mode immediately owns its camera");
    }
    for(auto kind:{Kind::lever})for(int fps:{30,60,120,144})for(auto side:{Side::automatic,Side::chloe_left,Side::chloe_right})
    {
        auto tested=observed;tested.kind=kind;
        Blend blend;
        for(int n=0;n<=fps;++n)
        {
            blend.update(tested,true,side,static_cast<double>(n)/fps,back,.4f);
            auto target=native_target,eye=native_eye;
            blend.adjust(false,target,native_target,focus,back);
            blend.adjust(true,eye,native_eye,focus,back);
            for(float x:eye)require(std::isfinite(x),"finite entry and pan output");
            if(n==fps)
            {
                const auto profile=framing(kind,side==Side::automatic?Side::chloe_left:side);
                close(eye[1],3+profile.eye[1],.0001f,"measured eye height at every FPS");
                close(eye[0],12+profile.eye[0],.0001f,"measured horizontal composition");
                close(target[0],12+profile.target[0],.0001f,"measured target composition");
                auto above=native_eye;above[1]+=.5f;blend.adjust(true,above,native_eye,focus,back);
                close(above[1],eye[1]+.5f,.0001f,"vertical pan preserved for candidate arc");
                auto repeat=native_eye;blend.adjust(true,repeat,native_eye,focus,back);
                require(repeat==eye,"inverse-arc evaluation cannot accumulate offsets");
            }
        }
        auto idle=observed;idle.kind=Kind::none;
        for(int n=1;n<=fps;++n)blend.update(idle,false,side,1.+static_cast<double>(n)/fps,back);
        auto eye=native_eye;require(!blend.adjust(true,eye,native_eye,focus,back)&&eye==native_eye,"exact native restoration after exit");
    }
    // Exercise the actual adapter: target and eye must share one controller
    // state even though the reference callbacks have different lambda types.
    put(camera.at(),0,base+0x298E820);put(camera.at(),0x128,0u);put(camera.at(),0x500,.4f);
    put(camera.at(),0xBC,9u);put(camera.at(),0x108,indirect.at());put(camera.at(),0x110,7u);
    runtime.request(true,Side::automatic);
    Vector eye{},target{};
    for(int n=0;n<26;++n)
    {
        target=native_target;eye=native_eye;
        runtime.adjust(false,camera.bytes.data(),target.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_target;});
        runtime.adjust(true,camera.bytes.data(),eye.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_eye;});
        Sleep(10);
    }
    close(eye[1],4.0132f,.0001f,"native callback shared target/eye selection");
    const auto settled_lever_eye=eye,settled_lever_target=target;
    std::thread lever_worker([&]{
        eye=native_eye;target=native_target;
        runtime.adjust(true,camera.bytes.data(),eye.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_eye;});
        runtime.adjust(false,camera.bytes.data(),target.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_target;});
    });lever_worker.join();
    require(eye==settled_lever_eye&&target==settled_lever_target,"worker handoff restarted indoor lever camera");
    for(float weight:{0.f,.25f,.5f,.75f,1.f})
    {
        runtime.request_weight(weight);eye=native_eye;target=native_target;
        runtime.adjust(true,camera.bytes.data(),eye.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_eye;});
        runtime.adjust(false,camera.bytes.data(),target.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_target;});
        for(unsigned axis=0;axis<3;++axis)
        {
            close(eye[axis],native_eye[axis]+(settled_lever_eye[axis]-native_eye[axis])*weight,.00001f,"weighted indoor eye");
            close(target[axis],native_target[axis]+(settled_lever_target[axis]-native_target[axis])*weight,.00001f,"weighted indoor target");
        }
    }
    put(base,0x3EC258C,std::uint8_t{1});Sleep(6);eye=native_eye;
    runtime.adjust(true,camera.bytes.data(),eye.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_eye;});
    require(eye==native_eye,"Photo Mode retains its own camera");put(base,0x3EC258C,std::uint8_t{0});
    // The user's 60921d recording measures the side/back correction after a
    // manual pan. Compare the new translation with the old build's measured
    // output, accounting for that pan rather than guessing a root-local shift.
    // The body focus and downstream world collision are not recorded here.
    for(int fps:{30,60,120,144})
    {
        namespace ref=phone_framing_fixture;
        FocusShift shift;Observation phone{};
        phone.kind=Kind::phone_photo;phone.player=1;phone.generation=1;phone.root=ref::root;
        const auto world=[&](const Vector &p){return Vector{
            ref::root[12]+p[0]*ref::root[0]+p[2]*ref::root[8],ref::root[13]+p[1],
            ref::root[14]+p[0]*ref::root[2]+p[2]*ref::root[10],1};};
        const auto native_reference=world({-.3f,1.5f,-4.f,1});
        auto old_shift=world(ref::old_profile);
        for(unsigned axis=0;axis<3;++axis)old_shift[axis]-=native_reference[axis];
        const float yaw=std::atan2(ref::observed_back[0],ref::observed_back[2])-
            std::atan2(ref::entry_back[0],ref::entry_back[2]);
        const Vector old_panned{std::cos(yaw)*old_shift[0]+std::sin(yaw)*old_shift[2],
            old_shift[1],-std::sin(yaw)*old_shift[0]+std::cos(yaw)*old_shift[2],0};
        for(int frame=0;frame<=fps;++frame)
            shift.update(phone,true,static_cast<double>(frame)/fps,ref::entry_back,native_reference);
        Vector new_panned{};require(shift.apply(new_panned,ref::observed_back),"phone reference did not activate");
        for(unsigned axis=0;axis<3;++axis)
        {
            close(framing(Kind::phone_photo,Side::chloe_left).eye[axis],ref::corrected_profile[axis],.000001f,
                "phone profile does not match recorded correction");
            close(ref::observed_eye[axis]+new_panned[axis]-old_panned[axis],ref::desired_eye[axis],.0002f,
                "phone side correction misses held reference");
        }
        for(int frame=1;frame<=fps;++frame)
            shift.update(phone,false,1.+static_cast<double>(frame)/fps,ref::observed_back,native_reference);
        Vector restored{};require(!shift.apply(restored,ref::observed_back)&&restored==Vector{},
            "phone correction did not restore native view");
    }
    // Phone framing retains its shared-focus path. Its native curves
    // stay untouched by the independent compact map adapter.
    put(descriptor.at(),0x18,0x25D76468u);put(table.at(),0,0x7339D08Cu);put(instance.at(),0x118,0x5220C894u);
    put(camera.at(),0xBC,12u);runtime.request(false,Side::automatic,false,true);
    unsigned references=0;Vector phone_focus{};
    for(int n=0;n<28;++n)
    {
        phone_focus=focus;
        runtime.adjust_focus(camera.bytes.data(),phone_focus.data(),back.data(),false,[&](Vector &ref){++references;ref=native_eye;return true;});
        eye=native_eye;target=native_target;
        runtime.adjust(true,camera.bytes.data(),eye.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_eye;});
        runtime.adjust(false,camera.bytes.data(),target.data(),focus.data(),back.data(),false,[&](float,Vector &ref){ref=native_target;});
        require(eye==native_eye&&target==native_target,"phone never modifies individual native curve outputs");Sleep(10);
    }
    require(references==1,"reference getter called only once on entry");
    close(phone_focus[1],focus[1]+root[13]+framing(Kind::phone_photo,Side::chloe_left).eye[1]-native_eye[1],.0001f,"native focus adapter integrates calibration");
    put(camera.at(),0x330,back);
    for(unsigned n=0;n<32;++n)
    {
        Vector collision_focus=focus;
        runtime.adjust_focus(camera.bytes.data(),collision_focus.data(),nullptr,false,[&](Vector &ref){++references;ref=native_eye;return true;});
        for(unsigned axis=0;axis<4;++axis)close(collision_focus[axis],phone_focus[axis],.00001f,"null-direction collision focus disagrees with rendered focus");
    }
    require(references==1,"null-direction collision query rearmed phone framing");
    for(float weight:{0.f,.25f,.5f,.75f,1.f})
    {
        runtime.request_weight(weight);Vector point=focus;
        runtime.adjust_focus(camera.bytes.data(),point.data(),back.data(),false,[&](Vector &ref){ref=native_eye;return true;});
        for(unsigned axis=0;axis<3;++axis)close(point[axis],focus[axis]+(phone_focus[axis]-focus[axis])*weight,.00001f,"weighted phone focus");
    }
    // Drive the actual guarded adapter, not only its blending formula. Native
    // inverse queries may arrive before rendering and omit their direction.
    // Panning, moving roots and candidate order must not split those two views.
    simulated_clock=true;
    for(int fps:{30,60,120,144})
    {
        put(camera.at(),0xBC,static_cast<unsigned>(1000+fps));
        unsigned calibrations=0;Vector previous{};
        for(int frame=0;frame<=fps*2;++frame)
        {
            simulated_seconds=1000.+fps+static_cast<double>(frame)/fps;
            const float seconds=static_cast<float>(frame)/fps,yaw=seconds*.8f;
            const Vector pan{std::sin(yaw),0,-std::cos(yaw),0};
            put(camera.at(),0x330,pan);
            auto walking=root;walking[12]+=seconds*.25f;put(data.at(),0x1C0,walking);
            auto baseline=focus;baseline[0]+=seconds*.25f;
            const bool enabled=frame<=fps;
            runtime.request(false,Side::automatic,false,enabled);
            const auto original_bytes=camera.bytes;
            Vector rendered=baseline,collision=baseline;
            const auto reference=[&](Vector &out){++calibrations;out=native_eye;out[0]+=seconds*.25f;return true;};
            const auto render=[&]{runtime.adjust_focus(camera.bytes.data(),rendered.data(),pan.data(),false,reference);};
            const auto constrain=[&]{runtime.adjust_focus(camera.bytes.data(),collision.data(),nullptr,false,reference);};
            if(frame%2){render();constrain();}else{constrain();render();}
            for(unsigned axis=0;axis<4;++axis)close(rendered[axis],collision[axis],.00001f,"panning collision/render focus split");
            for(int candidate=0;candidate<=16;++candidate)
            {
                const float arc=(frame%2?16-candidate:candidate)/16.f;
                Vector visible{},constrained{},candidate_focus=baseline;
                runtime.adjust_focus(camera.bytes.data(),candidate_focus.data(),nullptr,false,reference);
                game_eye(camera.bytes.data(),visible.data(),rendered.data(),pan.data(),arc,1.f);
                game_eye(camera.bytes.data(),constrained.data(),candidate_focus.data(),pan.data(),arc,1.f);
                for(unsigned axis=0;axis<3;++axis)close(visible[axis],constrained[axis],.00001f,"inverse candidate disagrees with displayed eye");
            }
            require(camera.bytes==original_bytes,"query changed native camera state");
            if(frame)for(unsigned axis=0;axis<3;++axis)require(std::abs(rendered[axis]-previous[axis])<.65f,"interaction focus jumped during normal pan/entry/exit");
            if(frame==fps*2)require(rendered==baseline,"toggle-off did not restore moving native focus");
            previous=rendered;
        }
        require(calibrations==1,"candidate order/panning recalibrated interaction");
    }
    // Camera jobs can migrate to a worker which has never evaluated this
    // controller. Transition ownership must follow the camera, not the thread.
    // The old TLS adapter restarted at native focus on each such handoff.
    put(data.at(),0x1C0,root);put(camera.at(),0x330,back);
    for(int fps:{30,60,120,144})
    {
        put(camera.at(),0xBC,static_cast<unsigned>(2000+fps));
        runtime.request(false,Side::automatic,false,true);
        unsigned calibrations=0;Vector settled{};
        for(int frame=0;frame<=fps;++frame)
        {
            simulated_seconds=2000.+fps+static_cast<double>(frame)/fps;
            Vector result=focus;
            auto evaluate=[&]{runtime.adjust_focus(camera.bytes.data(),result.data(),back.data(),false,
                [&](Vector &ref){++calibrations;ref=native_eye;return true;});};
            if(frame==fps/2||frame==fps){std::thread worker(evaluate);worker.join();}else evaluate();
            if(frame==fps/2-1)settled=result;
            if(frame>=fps/2)require(result==settled,"worker handoff restarted phone camera transition");
        }
        require(calibrations==1,"worker handoff recalibrated camera reference");
        // Two concurrent candidate queries must also observe a single entry
        // calibration, without racing state publication or changing the source.
        put(camera.at(),0xBC,static_cast<unsigned>(3000+fps));
        Vector a=focus,b=focus;std::atomic<unsigned> simultaneous_references{0};
        auto concurrent=[&](Vector &out){runtime.adjust_focus(camera.bytes.data(),out.data(),back.data(),false,
            [&](Vector &ref){++simultaneous_references;ref=native_eye;return true;});};
        std::thread first([&]{concurrent(a);}),second([&]{concurrent(b);});first.join();second.join();
        require(a==b&&simultaneous_references==1,"concurrent queries split camera calibration");
    }
    simulated_clock=false;put(data.at(),0x1C0,root);
    put(camera.at(),0x330,back);put(camera.at(),0xBC,12u);
    runtime.request(false,Side::automatic,false,true);
    phone_focus=focus;runtime.adjust_focus(camera.bytes.data(),phone_focus.data(),back.data(),true,[&](Vector &ref){ref=native_eye;return true;});
    require(phone_focus==focus,"accepted action cameras excluded from focus shift");
    put(base,0x3EC258C,std::uint8_t{1});Sleep(6);phone_focus=focus;
    runtime.adjust_focus(camera.bytes.data(),phone_focus.data(),back.data(),false,[&](Vector &ref){ref=native_eye;return true;});
    require(phone_focus==focus,"native focus adapter excludes Photo Mode");put(base,0x3EC258C,std::uint8_t{0});
    put(descriptor.at(),0x18,0x25D76468u);put(table.at(),0,0x7339D08Cu);runtime.request(true,Side::automatic);
    put(instance.at(),0x118,0x778714AAu);put(camera.at(),0,base+0x2981C98);put(camera.at(),0xBC,9u);
    put(camera.at(),0x108,indirect.at());put(camera.at(),0x110,7u);
    second_camera.bytes=camera.bytes;put(second_camera.at(),0xBC,10u);
    const std::array<float,8> original{12,4.6f,22.5f,1,0,0,0,1};std::array<float,8> output{};
    for(int n=0;n<26;++n){require(callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true)==output.data(),"native return retained");std::array<float,8> second{};callback(second_camera.bytes.data(),second.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);Sleep(10);}
    close(output[0],12.1671f,.001f,"outdoor eye horizontal");close(output[1],3.8204f,.001f,"outdoor screenshot eye height");
    const auto settled_outdoor=output;
    std::thread outdoor_worker([&]{callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);});outdoor_worker.join();
    require(output==settled_outdoor,"worker handoff restarted authored lever camera");
    for(float weight:{0.f,.25f,.5f,.75f,1.f})
    {
        runtime.request_weight(weight);
        callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
        for(unsigned axis=0;axis<3;++axis)close(output[axis],original[axis]+(settled_outdoor[axis]-original[axis])*weight,.0001f,"weighted outdoor eye");
        if(weight==0)require(output==original,"standard authored camera must restore exact pose");
    }
    require(original[1]==4.6f,"source authored pose unchanged");
    put(instance.at(),0x118,0x187AE500u);
    for(int n=0;n<46;++n){callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);Sleep(10);}
    require(output==original,"following authored shot restores exactly");
    // All remaining options may be enabled, but Inspect must remain native.
    // Exercise both former Zoom and shared controllers, including manual pan.
    put(descriptor.at(),0x18,0xA92FAAF1u);runtime.request(true,Side::automatic,true,true);
    simulated_clock=true;
    unsigned retired_references=0;
    for(int fps:{30,60,120,144})for(auto type:{0x2992170u,0x298E820u,0x2981C98u})
    {
        put(camera.at(),0,base+type);put(camera.at(),0xBC,static_cast<unsigned>(fps+type));
        put(camera.at(),0x894,0x7C507BD0u);
        for(int frame=0;frame<=fps;++frame)
        {
            simulated_seconds=10000.+type+fps+static_cast<double>(frame)/fps;
            const float yaw=static_cast<float>(frame)/fps;
            const Vector pan{std::sin(yaw),0,-std::cos(yaw),0};
            auto anchor=focus,eye=native_eye,target=native_target;const auto untouched=camera.bytes;
            runtime.adjust_focus(camera.bytes.data(),anchor.data(),pan.data(),false,
                [&](Vector &ref){++retired_references;ref=native_eye;return true;});
            runtime.adjust_compact(camera.bytes.data(),eye.data(),focus.data(),pan.data(),false,
                [&](Framing &ref){++retired_references;ref={native_eye,native_target};return true;});
            runtime.adjust(true,camera.bytes.data(),eye.data(),focus.data(),pan.data(),false,
                [&](float,Vector &ref){++retired_references;ref=native_eye;});
            runtime.adjust(false,camera.bytes.data(),target.data(),focus.data(),pan.data(),false,
                [&](float,Vector &ref){++retired_references;ref=native_target;});
            callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
            require(anchor==focus&&eye==native_eye&&target==native_target&&output==original,
                "retired inspection changed native camera output");
            require(camera.bytes==untouched,"retired inspection changed native controller");
        }
    }
    require(retired_references==0,"retired inspection performed hidden calibration");
    simulated_clock=false;
    // Replay every distinct base/gesture/controller state from the user's
    // grenade and treasure pickup recording through the guarded native reader.
    Block gesture_layer,gesture_groups,gesture_group,gesture_rows;
    std::array<Block,8> base_clips{},gesture_clips{};
    put(animation.at(),0x28,2u);put(animation.at(),0x2C,2u);
    put(table.at(),0,0x7339D08Cu);put(table.at(),8,layer.at());put(table.at(),20,std::uint8_t{1});
    put(table.at(),32,0x66B82091u);put(table.at(),40,gesture_layer.at());put(table.at(),52,std::uint8_t{1});
    put(gesture_layer.at(),0,base+0x2B0ABB0);put(gesture_layer.at(),0x4F8,gesture_groups.at());put(gesture_layer.at(),0x500,1u);
    put(gesture_groups.at(),0,gesture_group.at());put(gesture_group.at(),0,gesture_rows.at());
    put(camera.at(),0,base+0x298E820);put(camera.at(),0xBC,13u);
    runtime.request(true,Side::automatic,true,true); // Remaining options must not revive crouch framing.
    unsigned pickup_references=0;
    for(const auto &frame:interaction_fixture::pickup_states)
    {
        put(descriptor.at(),0x18,frame.state);
        put(camera.at(),0x11C,frame.crouch_preset?0x91FA4BFDu:0x61F21116u);
        std::uint16_t base_count=0,gesture_count=0;
        for(unsigned n=0;n<8;++n)
        {
            if(frame.base[n])
            {put(base_clips[n].at(),0,base+0x2B0C730);put(base_clips[n].at(),0x118,frame.base[n]);put(instances.at(),n*8,base_clips[n].at());++base_count;}
            if(frame.gesture[n])
            {put(gesture_clips[n].at(),0,base+0x2B0C730);put(gesture_clips[n].at(),0x118,frame.gesture[n]);put(gesture_rows.at(),n*8,gesture_clips[n].at());++gesture_count;}
        }
        put(group.at(),0x12,base_count);put(gesture_group.at(),0x12,gesture_count);
        require(observe(read,base,observed,true,true)&&observed.kind==Kind::none,"recorded pickups retain native view");
        Sleep(5);auto anchor=focus;
        runtime.adjust_focus(camera.bytes.data(),anchor.data(),back.data(),false,[&](Vector &ref){++pickup_references;ref=native_eye;return true;});
        require(anchor==focus,"pickup replay retains exact native camera focus");
        auto pickup_eye=native_eye;
        runtime.adjust_compact(camera.bytes.data(),pickup_eye.data(),focus.data(),back.data(),false,
            [&](Framing &ref){++pickup_references;ref={native_eye,native_target};return true;});
        require(pickup_eye==native_eye,"compact camera incorrectly reframed recorded pickup");
    }
    require(pickup_references==0,"no hidden camera activation during either recorded pickup");
    // The retired crouch camera must never activate on these recorded uphill
    // and left-turn blends, even with every remaining interaction option on.
    for(bool slope:{true,false})
    {
        const auto &bases=slope?framing_fixture::slope_base:framing_fixture::left_turn_base;
        const auto &gestures=slope?framing_fixture::slope_gesture:framing_fixture::left_turn_gesture;
        put(descriptor.at(),0x18,0xE1939F43u);put(camera.at(),0x11C,0x91FA4BFDu);
        std::uint16_t base_count=0,gesture_count=0;
        for(unsigned n=0;n<8;++n)
        {
            if(bases[n]){put(base_clips[n].at(),0,base+0x2B0C730);put(base_clips[n].at(),0x118,bases[n]);put(instances.at(),n*8,base_clips[n].at());++base_count;}
            if(gestures[n]){put(gesture_clips[n].at(),0,base+0x2B0C730);put(gesture_clips[n].at(),0x118,gestures[n]);put(gesture_rows.at(),n*8,gesture_clips[n].at());++gesture_count;}
        }
        put(group.at(),0x12,base_count);put(gesture_group.at(),0x12,gesture_count);
        require(observe(read,base,observed,true,true)&&observed.kind==Kind::none,"retired uphill/turn crouch must retain native view");
        // Exercise actual eye/target callbacks, every candidate arc and manual
        // pan across more than a blend duration; untouched output is required.
        simulated_clock=true;
        for(int fps:{30,60,120,144})for(int frame=0;frame<=fps;++frame)
        {
            simulated_seconds=8000.+(slope?0:1000)+fps+static_cast<double>(frame)/fps;
            const float yaw=static_cast<float>(frame)/fps;
            const Vector pan{std::sin(yaw),0,-std::cos(yaw),0};
            for(int candidate=0;candidate<=16;++candidate)
            {
                Vector eye{},target{};const float arc=candidate/16.f;
                game_eye(camera.bytes.data(),eye.data(),focus.data(),pan.data(),arc,1.f);
                game_target(camera.bytes.data(),target.data(),focus.data(),pan.data(),arc,up.data());
                const auto expected_eye=eye,expected_target=target,expected_focus=focus;
                auto anchor=focus;const auto untouched=camera.bytes;
                runtime.adjust_focus(camera.bytes.data(),anchor.data(),pan.data(),false,
                    [&](Vector &ref){++pickup_references;ref=native_eye;return true;});
                const auto reference=[&](Framing &ref){++pickup_references;ref={native_eye,native_target};return true;};
                runtime.adjust_compact(camera.bytes.data(),eye.data(),focus.data(),pan.data(),false,reference);
                runtime.adjust_compact(camera.bytes.data(),target.data(),focus.data(),pan.data(),false,reference);
                require(eye==expected_eye&&target==expected_target&&anchor==expected_focus,
                    "retired crouch camera changed native candidate output");
                require(camera.bytes==untouched,"retired crouch camera changed native controller");
            }
        }
        simulated_clock=false;
        require(pickup_references==0,"retired crouch camera performed hidden calibration");
        put(gesture_clips[0].at(),0x118,0x48A4ECD6u);put(gesture_group.at(),0x12,std::uint16_t{1});
        require(observe(read,base,observed,true,true)&&observed.kind==Kind::none,"uphill pickup retains native view");
    }
    // Cutscene hold changes only the pose supplied to the existing animated
    // camera consumer. Timeline, animation, lens, reset flag and source pose stay native.
    for(auto rva:{0x1D00324u,0x1D03AE8u,0x1E8D731u,0x1C81960u})copy_native(file,base,rva,32);
    Block cinema_manager,cinema_handle,cinema_process,cinema_machine,cinema_current,cinema_descriptor,locators,locator_table,hierarchy,world;
    put(base,0x371A340,base+0x2B63370);put(base,0x371A348,0u);
    put(base,0x6C66478,cinema_manager.at());put(cinema_manager.at(),0x88,cinema_handle.at());put(cinema_manager.at(),0x90,40u);
    put(cinema_handle.at(),8,cinema_process.at());put(cinema_process.at(),0,base+0x2B957A8);put(cinema_process.at(),0xBC,40u);
    put(cinema_process.at(),0xC0,cinema_machine.at());put(cinema_machine.at(),0,cinema_current.at());
    put(cinema_current.at(),0x10,cinema_descriptor.at());put(cinema_descriptor.at(),0x18,0x24AC1F3Bu);
    put(player.at(),0x1E0,locators.at());put(locators.at(),0,1u);put(locators.at(),4,1u);put(locators.at(),8,locator_table.at());put(locators.at(),0x10,data.at());
    put(locator_table.at(),0x20,0x1EC37151u);put(locator_table.at(),0x24,std::int16_t{3});
    put(data.at(),0x20,hierarchy.at());put(data.at(),0x30+0xC8,hierarchy.at());put(hierarchy.at(),4,0x4B0F5DE3u);put(hierarchy.at(),0x10,std::uint16_t{651});
    put(data.at(),0x30+0xD8,world.at());put(data.at(),0x30+0xE0,std::uintptr_t{1});put(data.at(),0x30+0x40,std::uint64_t{8});put(data.at(),0x1C0,root);
    put(world.at(),96,Vector{10,5,15,1});put(camera.at(),0,base+0x2981C98);put(camera.at(),0xBC,900u);
    // Native pelvis bind axes: -X right, -Y forward, -Z up.
    const free_camera::Quaternion pelvis_bind{0,.707106781f,-.707106781f,0};
    put(world.at(),112,pelvis_bind);
    runtime.request(false,Side::automatic,false,false);
    const auto original_player=player.bytes,original_timeline=cinema_process.bytes,original_machine=cinema_machine.bytes,original_animation=animation.bytes;
    std::array<float,8> desired{};
    require(cutscene_follow_camera::pose(read,base,desired),"published animated hips available");
    runtime.request_cutscene_hold(1);
    callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
    for(unsigned i=0;i<8;++i)close(output[i],desired[i],.00001f,"cutscene follows live hips");
    const auto first_view=output;
    put(world.at(),96,Vector{13,7,16,1});
    callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
    close(output[0]-first_view[0],3,.00001f,"cutscene follows sideways movement");
    close(output[1]-first_view[1],2,.00001f,"cutscene follows animated hip height");
    close(output[2]-first_view[2],1,.00001f,"cutscene follows forward movement");
    // Leave root fixed: cutscene turns can occur entirely inside animation.
    // Positions below are the known rear-quarter offsets at 90/180/-90 degrees.
    const std::array<std::array<float,3>,3> turns{{
        {1.570796327f,11.82f,15.55f},{3.141592654f,12.55f,17.18f},{-1.570796327f,14.18f,16.45f}}};
    for(const auto &turn:turns)
    {
        const auto q=free_camera::multiply(free_camera::from_axis_angle({0,1,0},turn[0]),pelvis_bind);
        put(world.at(),112,q);
        callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
        close(output[0],turn[1],.00002f,"rear camera rotates with animated hips despite stationary root");
        close(output[1],6.84f,.00002f,"turn retains low hip-relative height");
        close(output[2],turn[2],.00002f,"rear camera cannot remain at the front after turning");
    }
    put(world.at(),112,pelvis_bind);
    require(player.bytes==original_player&&cinema_process.bytes==original_timeline&&cinema_machine.bytes==original_machine&&animation.bytes==original_animation,"hold never mutates playback or actor state");
    runtime.request_cutscene_hold(0);
    callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
    require(output==original,"release restores exact current authored input");
    runtime.request_cutscene_hold(1);put(data.at(),0x30+0x40,std::uint64_t{0});
    callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
    require(output==original,"unpublished hips preserve authored camera");put(data.at(),0x30+0x40,std::uint64_t{8});
    put(world.at(),112,Vector{});
    callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
    require(output==original,"unavailable hip orientation does not guess from stale root");
    put(world.at(),112,pelvis_bind);
    put(cinema_descriptor.at(),0x18,0xAB2104B9u);
    callback(camera.bytes.data(),output.data(),reinterpret_cast<void *>(0x1234),reinterpret_cast<void *>(0x5678),original.data(),true);
    require(output==original,"cutscene end cannot carry hold into gameplay");
    runtime.request_cutscene_hold(0);
    std::cout<<checks<<" interaction checks passed, including 30/60/120/144 FPS and native callbacks\n";
}
