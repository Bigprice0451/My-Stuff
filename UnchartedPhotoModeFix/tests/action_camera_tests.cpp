#include <Windows.h>
#include <MinHook.h>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
#include <thread>
inline bool entry_test_clock=false;
inline double entry_test_seconds=0;
BOOL WINAPI camera_test_counter(LARGE_INTEGER *counter)
{
    if(!entry_test_clock)return QueryPerformanceCounter(counter);
    LARGE_INTEGER frequency{};QueryPerformanceFrequency(&frequency);
    counter->QuadPart=static_cast<LONGLONG>(entry_test_seconds*frequency.QuadPart);return TRUE;
}
inline unsigned mapping_queries=0;
SIZE_T WINAPI observed_virtual_query(LPCVOID address,PMEMORY_BASIC_INFORMATION page,SIZE_T size)
{++mapping_queries;return VirtualQuery(address,page,size);}
#include "../src/native_camera_outfit.hpp"
namespace camera_outfit
{
inline unsigned gate_calls=0;
inline bool observed_allows_custom_camera(const void *camera,std::uintptr_t image,bool requested)
{++gate_calls;return allows_custom_camera(camera,image,requested);}
}
#define allows_custom_camera observed_allows_custom_camera
#define VirtualQuery observed_virtual_query
#define QueryPerformanceCounter camera_test_counter
#include "../src/native_lockpick_camera.hpp"
#undef QueryPerformanceCounter
#undef VirtualQuery
#undef allows_custom_camera
#include "ledge_entry_fixture.hpp"
namespace fixture
{
using namespace action_camera;
using Reader=void *(*)(void *,void *,std::uint32_t,std::uint32_t);
using Start=void *(*)(void *,void *,const void *);
using Target=void *(*)(void *,void *,const void *,const void *,float,const void *);
using Eye=void *(*)(void *,void *,const void *,const void *,float,float);
using Focus=void *(*)(void *,void *,const void *,const void *,void *);
using Damp=void *(*)(void *,void *,const void *,const void *,float,float);
Damp damp=nullptr;
Focus focus_callback=nullptr;
Reader reader=nullptr;Start start=nullptr;Target target=nullptr;Eye eye=nullptr;
using ZoomCopy=std::uintptr_t (*)(void *,const void *);
ZoomCopy zoom_copy=nullptr;
using Sway=void *(*)(void *,void *,const void *,const void *,void *);
Sway sway=nullptr;
void require(bool,const char *);
unsigned native_sway_calls=0;
int sway_time=17,sway_player=19;
void *native_sway(void *,void *out,const void *in,const void *time,void *player)
{
    require(time==&sway_time&&player==&sway_player,"sway stack argument ABI changed");
    ++native_sway_calls;std::memmove(out,in,32);
    static_cast<float *>(out)[4]+=.125f;return out;
}
Sway sway_site(std::uintptr_t return_rva);
Damp damp_site(std::uintptr_t return_rva)
{
    // Copy both stack float arguments into the outgoing x64 call frame.
    const std::array<unsigned char,41> stub{0x48,0x83,0xEC,0x38,
        0x48,0x8B,0x44,0x24,0x60,0x48,0x89,0x44,0x24,0x20,
        0x48,0x8B,0x44,0x24,0x68,0x48,0x89,0x44,0x24,0x28,
        0x48,0xB8,0,0,0,0,0,0,0,0,0xFF,0xD0,0x48,0x83,0xC4,0x38,0xC3};
    // Base is declared below; callers provide the absolute return address.
    auto *code=reinterpret_cast<unsigned char *>(return_rva-36);
    std::memcpy(code,stub.data(),stub.size());std::memcpy(code+26,&damp,8);
    FlushInstructionCache(GetCurrentProcess(),code,stub.size());return reinterpret_cast<Damp>(code);
}
std::uintptr_t base=0;
unsigned checks=0,created=0,removed=0,disabled=0,enabled_hooks=0,fail_create=0,fail_enable=0;
bool restricted=false;
int spawner=7,activation_output=9,instance=11;
alignas(16) Vector focus{-382.342693f,-1.5495267f,-53.064188f,1},up{0,1,0,0};
void require(bool ok,const char *why){++checks;if(!ok){std::cerr<<why<<'\n';std::exit(1);}}
void approximately(float a,float b,float error,const char *why){require(std::isfinite(a)&&std::abs(a-b)<=error,why);}
int focus_other=27,focus_anchor=28;
void *native_focus(void *,void *out,const void *other,const void *direction,void *anchor)
{
    require(other==&focus_other&&direction==up.data()&&anchor==&focus_anchor,"focus argument ABI shifted");
    std::memcpy(out,focus.data(),sizeof(focus));return out;
}
void *native_reader(void *,void *out,std::uint32_t,std::uint32_t sid)
{
    require(sid==123,"reader ABI shifted");auto *p=static_cast<std::byte *>(out);
    std::memset(p,0,settings_prefix_size);
    number(p,yaw_minimum,restricted?-30.f:-180.f);number(p,yaw_maximum,restricted?30.f:180.f);
    // Shipped edge endpoint values (the middle is independently calibrated).
    number(p,0x64,1.6f);number(p,0x68,-3.15f);number(p,0x74,.21f);
    number(p,0xAC,1.16f);number(p,0xB0,2.15f);number(p,0xBC,-1.f);
    number(p,vertical_input_speed,4.5f);
    return &spawner;
}
void *native_start(void *camera,void *out,const void *in)
{
    require(out==&activation_output&&in==&instance,"activation ABI shifted");
    auto *p=static_cast<std::byte *>(camera);std::uint32_t id;std::memcpy(&id,p+0x11C,4);
    require(reader(camera,p+0x5C0,id,123)==&spawner,"spawner return lost");
    // Native activation can inherit the preceding controller's vertical value.
    number(p,0x500,.17f);number(p,0x50C,.17f);return out;
}
void *native_target(void *camera,void *out,const void *f,const void *direction,float arc,const void *u)
{
    require(f==focus.data()&&u==up.data(),"target stack up-vector ABI shifted");
    const auto *p=static_cast<const std::byte *>(camera)+0x5C0;
    const auto &d=*static_cast<const Vector *>(direction);auto &v=*static_cast<Vector *>(out);
    const auto y=arc==.5f?0x98u:arc==0?0x74u:0xBCu;
    const auto radial=arc==.5f?0x9Cu:arc==0?0x78u:0xC0u;
    for(unsigned i=0;i<4;++i)v[i]=focus[i]-d[i]*scalar(p,radial)+up[i]*scalar(p,y);
    return out;
}
void *native_eye(void *camera,void *out,const void *f,const void *direction,float arc,float scale)
{
    require(f==focus.data()&&scale==1.f,"eye stack scale ABI shifted");
    const auto *p=static_cast<const std::byte *>(camera)+0x5C0;
    const auto &d=*static_cast<const Vector *>(direction);auto &v=*static_cast<Vector *>(out);
    const auto radius=arc==.5f?0x84u:arc==0?0x64u:0xACu;
    for(unsigned i=0;i<4;++i)v[i]=focus[i]+d[i]*scalar(p,radius)+up[i]*scalar(p,radius+4);
    return out;
}
std::uintptr_t native_zoom_copy(void *out,const void *source)
{std::memcpy(out,source,0x110);return 0x123456789ABCull;}
ZoomCopy zoom_copy_site(std::uintptr_t return_rva)
{
    // A native-shaped caller with a real, guarded return address. Preserve x64
    // stack alignment/shadow space; the production detour sees this exact site.
    const std::array<unsigned char,21> stub{0x48,0x83,0xEC,0x28,0x48,0xB8,
        0,0,0,0,0,0,0,0,0xFF,0xD0,0x48,0x83,0xC4,0x28,0xC3};
    auto *code=reinterpret_cast<unsigned char *>(base+return_rva-16);
    std::memcpy(code,stub.data(),stub.size());std::memcpy(code+6,&zoom_copy,8);
    FlushInstructionCache(GetCurrentProcess(),code,stub.size());
    return reinterpret_cast<ZoomCopy>(code);
}
Sway sway_site(std::uintptr_t return_rva)
{
    // Preserve the fifth Windows x64 argument while creating a genuine native
    // return address. The detour must not infer ownership from arbitrary callers.
    const std::array<unsigned char,31> stub{0x48,0x83,0xEC,0x38,
        0x48,0x8B,0x44,0x24,0x60,0x48,0x89,0x44,0x24,0x20,0x48,0xB8,
        0,0,0,0,0,0,0,0,0xFF,0xD0,0x48,0x83,0xC4,0x38,0xC3};
    auto *code=reinterpret_cast<unsigned char *>(base+return_rva-26);
    std::memcpy(code,stub.data(),stub.size());std::memcpy(code+16,&sway,8);
    FlushInstructionCache(GetCurrentProcess(),code,stub.size());
    return reinterpret_cast<Sway>(code);
}
void original_bytes(const std::vector<char> &file,unsigned rva,std::size_t length)
{
    const auto *dos=reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data());
    const auto *nt=reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data()+dos->e_lfanew);
    const auto *section=IMAGE_FIRST_SECTION(nt);
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i,++section)
        if(rva>=section->VirtualAddress&&rva-section->VirtualAddress+length<=section->SizeOfRawData)
        {const auto offset=section->PointerToRawData+rva-section->VirtualAddress;require(offset+length<=file.size(),"fixture bounds");
            std::memcpy(reinterpret_cast<void *>(base+rva),file.data()+offset,length);return;}
    require(false,"native section missing");
}
void setup(std::byte *p,std::uintptr_t type,std::uint32_t sid)
{const auto vt=base+type;std::memcpy(p,&vt,8);std::memcpy(p+0x11C,&sid,4);}
void begin(std::byte *p)
{
    const auto before=mapping_queries;
    require(start(p,&activation_output,&instance)==&activation_output,"activation return changed");
    require(mapping_queries==before,"native-owned camera entry queried the Windows memory map");
}
}
MH_STATUS WINAPI MH_Initialize(){return MH_OK;}
MH_STATUS WINAPI MH_CreateHook(void *address,void *replacement,void **original)
{
    using namespace fixture;if(++created==fail_create)return MH_ERROR_MEMORY_ALLOC;
    switch(reinterpret_cast<std::uintptr_t>(address)-base){
    case 0x77FBF0:focus_callback=reinterpret_cast<Focus>(replacement);*original=reinterpret_cast<void *>(&native_focus);break;
    case 0x7204F6:require(replacement==reinterpret_cast<void *>(&native_ledge_damp_call_hook),"wrong native-call relay");*original=reinterpret_cast<void *>(base+0x7204F6);break;
    case 0x784EC0:reader=reinterpret_cast<Reader>(replacement);*original=reinterpret_cast<void *>(&native_reader);break;
    case 0x773680:start=reinterpret_cast<Start>(replacement);*original=reinterpret_cast<void *>(&native_start);break;
    case 0x77C850:target=reinterpret_cast<Target>(replacement);*original=reinterpret_cast<void *>(&native_target);break;
    case 0x77C920:eye=reinterpret_cast<Eye>(replacement);*original=reinterpret_cast<void *>(&native_eye);break;
    case 0x7955E0:zoom_copy=reinterpret_cast<ZoomCopy>(replacement);*original=reinterpret_cast<void *>(&native_zoom_copy);break;
    case 0x793000:sway=reinterpret_cast<Sway>(replacement);*original=reinterpret_cast<void *>(&native_sway);break;
    default:require(false,"unexpected hook (yaw accumulator must not be hooked)");}
    return MH_OK;
}
MH_STATUS WINAPI MH_RemoveHook(void *){++fixture::removed;return MH_OK;}
MH_STATUS WINAPI MH_EnableHook(void *){return ++fixture::enabled_hooks==fixture::fail_enable?MH_ERROR_MEMORY_PROTECT:MH_OK;}
MH_STATUS WINAPI MH_DisableHook(void *){++fixture::disabled;return MH_OK;}
int main(int argc,char **argv)
{
    using namespace fixture;require(argc==3,"hash-checked original game required");const std::string mode=argv[1];
    constexpr std::size_t image_size=0x4000000;
    base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,image_size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));require(base!=0,"allocation");
    std::ifstream input(argv[2],std::ios::binary);const std::vector<char> file{std::istreambuf_iterator<char>(input),{}};
    require(file.size()>1024&&file[0]=='M',"native PE missing");
    for(auto rva:{0x784EC0u,0x773680u,0x77C850u,0x77C920u,0x77F071u,0x774157u,0x77C595u,
        0x77F2F0u,0x77C4CCu,0x7955E0u,0x795500u,0x79C194u,0x793000u,0x798342u,0x799500u,0x79F42Bu,0x77FBF0u,0x7723E0u,0x18B7086u,0x1687C9Au,0x1687CB6u,0x1687CC8u,0x7204E3u,0x1E8D731u})original_bytes(file,rva,32);
    original_bytes(file,0x1D5560,0xD0);
    for(auto rva:{0x2BE91F4u,0x2BE8FB0u,0x2BE8E3Cu})original_bytes(file,rva,4);
    const auto *dos=reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data());
    const auto *nt=reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data()+dos->e_lfanew);
    for(auto vt:{0x2985388u,0x298E820u})for(auto off:{0x1F0u,0x2F8u,0x300u,0x308u})
    {original_bytes(file,vt+off,8);auto *value=reinterpret_cast<std::uintptr_t *>(base+vt+off);*value=base+*value-nt->OptionalHeader.ImageBase;}
    if(mode=="bad-signature")*reinterpret_cast<unsigned char *>(base+0x77C850)=0;
    if(mode=="bad-vtable")*reinterpret_cast<std::uintptr_t *>(base+0x2985388+0x308)=base+1;
    if(mode=="bad-damp-signature")*reinterpret_cast<unsigned char *>(base+0x7204E3)=0;
    if(mode=="create-failure")fail_create=7;if(mode=="enable-failure")fail_enable=7;
    if(mode=="settling-create-failure")fail_create=8;if(mode=="settling-enable-failure")fail_enable=8;
    Runtime runtime;const bool installed=runtime.install(base,image_size);
    // Older camera fixtures have no actor. The outfit gate is exercised with
    // a generation-owned actor separately below.
    runtime.request_outfit_gate(false);
    if(mode=="bad-damp-signature"||mode=="settling-create-failure"||mode=="settling-enable-failure")
    {
        require(installed&&runtime.ready()&&!runtime.settling_ready(),"optional failure disabled base cameras");
        require(runtime.error()==nullptr&&runtime.settling_error()!=nullptr,"optional failure status is ambiguous");
        require(removed==0&&disabled==(mode=="settling-enable-failure"?1u:0u),"optional failure rolled back base hooks");
        std::array<std::byte,0x800> ledge{},lock{};
        setup(ledge.data(),0x2985388,0x507B0BFE);setup(lock.data(),0x298E820,ordinary_settings);
        runtime.request_ledge(true,false);runtime.request(true,false);begin(ledge.data());begin(lock.data());
        require(scalar(ledge.data(),0x500)==.5f&&scalar(lock.data(),0x500)==.5f,"optional failure broke actual base-camera activation");
        std::cout<<mode<<": "<<checks<<" checks passed; base cameras retained\n";return 0;
    }
    if(mode!="normal")
    {require(!installed&&!runtime.ready(),"bad installation accepted");if(fail_create)require(removed==6,"rollback creation");if(fail_enable)require(disabled==7,"rollback enable");
        std::cout<<mode<<": "<<checks<<" checks passed\n";return 0;}
    require(installed&&created==8&&enabled_hooks==8,"eight native hooks not installed");
    require(runtime.settling_ready(),"optional settling hook unavailable");
    damp=reinterpret_cast<Damp>(native_ledge_damp_callback);
    // Execute the real, hash-checked native spring kernel through a native-shaped
    // call site. Compare its untouched channels and actual settling at three FPS.
    const auto spring=damp_site(base+0x7204FB);
    const auto native_spring=reinterpret_cast<Damp>(base+0x1D5560);
    std::array<std::byte,0x7200> damp_camera{};setup(damp_camera.data(),0x2985388,0x507B0BFE);
    runtime.request_ledge(true,false);begin(damp_camera.data());
    auto *velocity=damp_camera.data()+0x7030;
    for(int fps:{30,60,120,144})
    {
        Vector normal{2,3,4,1},fast=normal,destination{0,1,1,1},normal_velocity{};
        std::memset(velocity,0,16);
        for(int step=0;step<fps/2;++step)
        {
            Vector native_out{},fast_out{};
            native_spring(normal_velocity.data(),native_out.data(),normal.data(),destination.data(),1.f/fps,3.f);
            spring(velocity,fast_out.data(),fast.data(),destination.data(),1.f/fps,3.f);
            for(unsigned channel:{0u,2u,3u})
            {require(native_out[channel]==fast_out[channel],"vertical catch-up changed native horizontal/weight output");
             require(normal_velocity[channel]==scalar(static_cast<std::byte *>(velocity),channel*4),"vertical catch-up changed unrelated spring velocity");}
            require(fast_out[1]>=destination[1]-.0001f&&fast_out[1]<=fast[1]+.0001f,"vertical catch-up overshot or reversed");
            normal=native_out;fast=fast_out;
        }
        require(fast[1]-destination[1]<(normal[1]-destination[1])*.35f,"high-hang anchor did not settle materially faster");
    }
    for(int scenario=0;scenario<5;++scenario)
    {
        setup(damp_camera.data(),scenario==2?0x298E820:0x2985388,scenario==2?ordinary_settings:0x507B0BFE);
        runtime.request_ledge(scenario!=0,false);
        Vector from{2,3,4,1},destination{0,scenario==1?4.f:1.f,1,1},expected{},actual{},v{.2f,.4f,.6f,0},nv=v;
        std::memcpy(velocity,v.data(),16);
        const float dt=scenario==3?0.f:1.f/60;
        native_spring(nv.data(),expected.data(),from.data(),destination.data(),dt,3.f);
        (scenario==4?damp:spring)(velocity,actual.data(),from.data(),destination.data(),dt,3.f);
        require(actual==expected&&std::memcmp(velocity,nv.data(),16)==0,"disabled/upward/other-camera/zero-delta/foreign-caller spring changed");
    }
    std::array<std::byte,0x800> ledge{},lock{},other{};setup(ledge.data(),0x2985388,0x507B0BFE);setup(lock.data(),0x298E820,ordinary_settings);setup(other.data(),0x298E820,0x12345678);
    runtime.request_ledge(true,true);begin(ledge.data());
    require(scalar(ledge.data(),0x500)==.5f&&scalar(ledge.data(),0x50C)==.5f,"entry inherited wrong pitch");
    approximately(scalar(ledge.data()+0x5C0,vertical_input_speed),1.8f,.00001f,"vertical sensitivity not reduced");
    const auto initial=ledge;
    const auto mapping_before_orbit=mapping_queries;
    alignas(16) Vector rear{-.996069312f,0,-.088576496f,0},camera{},aim{};
    require(eye(ledge.data(),camera.data(),focus.data(),rear.data(),.5f,1.f)==camera.data(),"eye return ABI");
    require(target(ledge.data(),aim.data(),focus.data(),rear.data(),.5f,up.data())==aim.data(),"target return ABI");
    const Vector expected{-384.241882f,-4.3415365f,-52.8398094f,1};
    for(unsigned i=0;i<4;++i)approximately(camera[i],expected[i],.0001f,"measured reference camera not reproduced");
    float length=0;for(unsigned i=0;i<3;++i)length+=(aim[i]-camera[i])*(aim[i]-camera[i]);length=std::sqrt(length);
    const Vector forward{.889534950f,.451242983f,.071465433f,0};
    for(unsigned i=0;i<3;++i)approximately((aim[i]-camera[i])/length,forward[i],.0001f,"reference viewing angle not reproduced");
    require(ledge==initial,"orbit callback changed native input/controller state");
    require(mapping_queries==mapping_before_orbit,"orbit queried the Windows memory map");
    // Sweep a full orbit: no clamping, sticky seed, or angular dead zone.
    for(int degree=-180;degree<=180;++degree)
    {
        const float radians=degree*.017453292519943295f;Vector native{std::sin(radians),0,std::cos(radians),0},saved=native;
        eye(ledge.data(),camera.data(),focus.data(),native.data(),.5f,1.f);
        target(ledge.data(),aim.data(),focus.data(),native.data(),.5f,up.data());
        require(native==saved&&ledge==initial,"pan mutated caller inputs");
        const float actual=std::atan2(camera[0]-focus[0],camera[2]-focus[2]);
        approximately(std::remainder(actual-(radians+ledge_yaw*.017453292519943295f),6.283185307f),0,.0001f,"horizontal pan restricted");
    }
    eye(ledge.data(),camera.data(),focus.data(),rear.data(),1.f,1.f);target(ledge.data(),aim.data(),focus.data(),rear.data(),1.f,up.data());
    require(mapping_queries==mapping_before_orbit,"pan sweep queried the Windows memory map");
    require(camera[1]>focus[1]+2.f&&aim[1]<camera[1]-3.f,"upper travel cannot look down over ledge");
    // Reloading or cloning a controller during a hang must never recenter input.
    number(ledge.data(),0x500,.83f);number(ledge.data(),0x50C,.83f);
    for(int i=0;i<1000;++i)reader(ledge.data(),ledge.data()+0x5C0,0x507B0BFE,123);
    approximately(scalar(ledge.data(),0x500),.83f,0,"preset reload reset vertical pan");
    approximately(scalar(ledge.data()+0x5C0,vertical_input_speed),1.8f,.00001f,"sensitivity accumulated over reloads");
    auto clone=ledge;eye(clone.data(),camera.data(),focus.data(),rear.data(),1.f,1.f);require(clone==ledge,"clone rearmed a camera seed");
    require(mapping_queries==mapping_before_orbit,"native-owned settings reload queried the Windows memory map");
    std::array<std::byte,settings_prefix_size> external_settings{};
    const auto before_external=mapping_queries;
    require(reader(ledge.data(),external_settings.data(),0x507B0BFE,123)==&spawner,"external settings reader return changed");
    require(mapping_queries==before_external+1,"unfamiliar settings destination lost its mapping guard");
    begin(lock.data());require(scalar(lock.data()+0x5C0,0x98)==-.78f,"lockpick middle changed");
    approximately(scalar(lock.data()+0x5C0,vertical_input_speed),4.5f,0,"lockpick sensitivity changed");
    require(scalar(lock.data()+0x5C0,0xB0)-scalar(lock.data()+0x5C0,0x68)>4.f,"lockpick vertical range compressed");
    runtime.request_ledge(false,false);begin(ledge.data());require(scalar(ledge.data(),0x500)==.17f,"disabled activity modified");
    require(scalar(lock.data()+0x5C0,0x98)==-.78f,"ledge choice changed lockpick");
    begin(other.data());require(scalar(other.data(),0x500)==.17f,"unrelated controller modified");
    restricted=true;begin(lock.data());require(scalar(lock.data(),0x500)==.17f,"authored constraints ignored");restricted=false;
    runtime.request_ledge(true,false);begin(ledge.data());
    Vector invalid{NAN,0,1,0},unused{};require(!orbit(invalid,Activity::ledge,View::rear_quarter,unused),"invalid direction accepted");
    std::array<std::byte,settings_prefix_size> bad{};number(bad.data(),yaw_minimum,-180);number(bad.data(),yaw_maximum,180);number(bad.data(),0xB0,NAN);auto unchanged=bad;
    require(!apply(bad.data(),Activity::ledge,View::rear_quarter)&&bad==unchanged,"partial invalid profile write");
    runtime.request_ledge(true,false,100);begin(ledge.data());
    approximately(scalar(ledge.data()+0x5C0,vertical_input_speed),4.5f,0,"100 percent should be native input speed");
    std::array<std::byte,0xA00> zoom{};setup(zoom.data(),0x2992170,0);
    std::array<std::byte,0x110> source{};number(source.data(),0,.59f);number(source.data(),4,.81f);number(source.data(),8,.27f);
    auto *record=zoom.data()+0x8A0;
    source[0xA4]=std::byte{1};
    const auto source_before=source;
    const auto reload=zoom_copy_site(0x795512),activate=zoom_copy_site(0x79C1A6);
    const auto query_count=mapping_queries;
    for(auto sid:standing_aim_settings)
    {
        std::memcpy(zoom.data()+0x894,&sid,4);
        for(auto caller:{reload,activate})for(unsigned repeat=0;repeat<100;++repeat)
        {
            require(caller(record,source.data())==0x123456789ABCull,"zoom copier return ABI lost");
            for(unsigned i=0;i<3;++i)approximately(scalar(record,i*4),scalar(source.data(),i*4)+aim_offset_delta[i],.00001f,"reference aim offset wrong or cumulative");
            require(!std::memcmp(record+12,source.data()+12,source.size()-12),"aim changed lens/target/other settings");
        }
    }
    require(source==source_before,"shared source asset changed");
    require(mapping_queries==query_count,"aim copy queries Windows memory map");
    zoom_copy(record,source.data());require(!std::memcmp(record,source.data(),source.size()),"unrelated copy call changed");
    runtime.request_aim(false);reload(record,source.data());require(!std::memcmp(record,source.data(),source.size()),"disabled aiming changed");
    // Independent comfort toggle: restore native alpha/target/lens, no drift.
    runtime.request_aim_bob(true);
    for(bool wider:{false,true})for(auto caller:{reload,activate})
    {
        runtime.request_aim(wider);
        for(unsigned repeat=0;repeat<200;++repeat)
        {
            caller(record,source.data());auto expected=source;
            if(wider)apply_aim_offset(expected.data());
            require(!std::memcmp(record,expected.data(),expected.size()),"bob toggle changed unrelated aim fields");
        }
    }
    require(source==source_before,"bob changed shared source");
    zoom_copy(record,source.data());require(!std::memcmp(record,source.data(),source.size()),"bob touched cached or unrelated copy");
    runtime.request_aim(false);runtime.request_aim_bob(false);activate(record,source.data());
    require(!std::memcmp(record,source.data(),source.size()),"turning bob reduction off failed to restore native sway");
    runtime.request_aim_bob(true);
    runtime.request_aim(true);const std::uint32_t sniper=0x2D4C7395;std::memcpy(zoom.data()+0x894,&sniper,4);
    activate(record,source.data());require(!std::memcmp(record,source.data(),source.size()),"scope view changed");
    const auto ordinary=standing_aim_settings[0];std::memcpy(zoom.data()+0x894,&ordinary,4);
    std::uint32_t other_player=1;std::memcpy(zoom.data()+0x128,&other_player,4);
    activate(record,source.data());require(!std::memcmp(record,source.data(),source.size()),"other player changed");
    // The comfort setting bypasses only procedural camera oscillation. It
    // leaves native controller, lens, aim input, weapon sway and source intact.
    std::uint32_t local_player=0;std::memcpy(zoom.data()+0x128,&local_player,4);
    alignas(16) std::array<float,8> transform{1,2,3,1,0,0,0,1},out{};
    const auto original_transform=transform;
    const auto before_sway=zoom;
    const auto sway_queries=mapping_queries;
    for(auto sid:standing_aim_settings)
    {
        std::memcpy(zoom.data()+0x894,&sid,4);
        const auto controller=zoom;
        for(auto site:{0x798362u,0x799517u,0x79F43Fu})
        {
            auto call=sway_site(site);
            for(bool reduce:{false,true,false,true})
            {
                runtime.request_aim_bob(reduce);const auto calls=native_sway_calls;
                require(call(zoom.data()+0x9F0,out.data(),transform.data(),&sway_time,&sway_player)==out.data(),"sway return pointer changed");
                auto expected=transform;if(!reduce)expected[4]+=.125f;
                require(out==expected,"procedural motion bypass did not follow toggle");
                require(native_sway_calls==calls+!reduce,"wrong native sway delegation");
                require(zoom==controller&&transform==original_transform,"sway changed source/controller");
            }
        }
    }
    require(mapping_queries==sway_queries,"motion path queried Windows memory map");
    auto call=sway_site(0x798362);
    std::memcpy(zoom.data()+0x894,&sniper,4);
    auto native_calls=native_sway_calls;
    call(zoom.data()+0x9F0,out.data(),transform.data(),&sway_time,&sway_player);
    require(native_sway_calls==++native_calls,"scope sway intercepted");
    std::memcpy(zoom.data()+0x894,&ordinary,4);std::memcpy(zoom.data()+0x128,&other_player,4);
    call(zoom.data()+0x9F0,out.data(),transform.data(),&sway_time,&sway_player);
    require(native_sway_calls==++native_calls,"other player sway intercepted");
    std::memcpy(zoom.data()+0x128,&local_player,4);
    sway(zoom.data()+0x9F0,out.data(),transform.data(),&sway_time,&sway_player);
    require(native_sway_calls==++native_calls,"unrelated sway caller intercepted");
    zoom=before_sway;
    number(source.data(),8,NAN);auto invalid_source=source;
    require(!apply_aim_offset(source.data())&&source==invalid_source,"malformed aim data partly written");
    // Actual native focus callback + generation-owned locator/world-cache layout.
    // Repeated inverse-arc evaluations must not integrate extra motion or mutate
    // caller/controller/animation state. No animation calls or heap queries.
    std::array<std::byte,0x1F0> player{};
    std::array<std::byte,16> indirect{};
    std::array<std::byte,0x30> animation{};
    std::array<std::byte,0x200> data{};
    std::array<std::byte,0x20> hierarchy{},locators{};
    std::array<std::byte,96> locator_records{};
    std::array<std::byte,128> world{};
    auto put=[]<class T>(auto &object,std::size_t offset,const T &value){std::memcpy(object.data()+offset,&value,sizeof(value));};
    const std::uint32_t generation=1234;
    put(ledge,0x108,indirect.data());put(ledge,0x110,generation);put(indirect,8,player.data());
    const void *current_handle=indirect.data();
    std::memcpy(reinterpret_cast<void *>(base+camera_outfit::player_handle_rva),&current_handle,sizeof(current_handle));
    std::memcpy(reinterpret_cast<void *>(base+camera_outfit::player_handle_rva+8),&generation,sizeof(generation));
    put(player,0,base+0x2A4BFE8);put(player,0xBC,generation);put(player,0x170,std::uint32_t{0x3F334972});
    put(player,0x1A0,animation.data());put(player,0x1E0,locators.data());
    put(animation,0x20,data.data());put(locators,0x10,data.data());
    put(locators,0,std::uint32_t{3});put(locators,4,std::uint32_t{2});put(locators,8,locator_records.data());
    put(data,0x20,hierarchy.data());put(data,0xF8,hierarchy.data());put(data,0x108,world.data());
    put(hierarchy,4,std::uint32_t{0x4B0F5DE3});put(hierarchy,0x10,std::uint16_t{651});
    put(locator_records,48+0x20,std::uint32_t{0x1EC37151});put(locator_records,48+0x24,std::int16_t{3});
    Vector hips=focus;hips[1]=focus[1]+ledge_target_height+1.f;put(world,96,hips);
    const auto original_ledge=ledge;const auto original_world=world;
    const auto original_player=player;const auto original_data=data;const auto original_locators=locators;
    put(lock,0x108,indirect.data());put(lock,0x110,generation);
    put(zoom,0x108,indirect.data());put(zoom,0x110,generation);
    runtime.request_outfit_gate(true);
    // Zoom and action callbacks can precede controller-owner publication.
    put(lock,0x108,static_cast<void *>(nullptr));
    put(ledge,0x108,static_cast<void *>(nullptr));
    put(zoom,0x108,static_cast<void *>(nullptr));
    begin(lock.data());begin(ledge.data());
    require(scalar(lock.data(),0x500)==.5f&&scalar(ledge.data(),0x500)==.5f,"Western Chloe lost custom camera profiles before controller ownership");
    activate(record,source_before.data());
    approximately(scalar(record,0),scalar(source_before.data(),0)+aim_offset_delta[0],.00001f,"Western aiming camera was disabled");
    put(player,0x170,std::uint32_t{0x1AF14BC6});
    begin(lock.data());begin(ledge.data());
    require(scalar(lock.data(),0x500)==.17f&&scalar(ledge.data(),0x500)==.17f,"sari action cameras were modified");
    activate(record,source_before.data());
    require(!std::memcmp(record,source_before.data(),source_before.size()),"sari aiming camera was modified");
    // The sari rejection must skip the second actor walk in each callback,
    // while producing exactly the native vectors (not just similar framing).
    const auto check_sari_callbacks=[&]
    {
        alignas(16) Vector out{},expected{};
        auto count=camera_outfit::gate_calls;
        native_focus(lock.data(),expected.data(),&focus_other,up.data(),&focus_anchor);
        require(focus_callback(lock.data(),out.data(),&focus_other,up.data(),&focus_anchor)==out.data()&&out==expected,"sari focus changed");
        require(camera_outfit::gate_calls==count+1,"sari focus repeated actor walk");
        count=camera_outfit::gate_calls;
        native_target(lock.data(),expected.data(),focus.data(),up.data(),.5f,up.data());
        require(target(lock.data(),out.data(),focus.data(),up.data(),.5f,up.data())==out.data()&&out==expected,"sari target changed");
        require(camera_outfit::gate_calls==count+1,"sari target repeated actor walk");
        count=camera_outfit::gate_calls;
        native_eye(lock.data(),expected.data(),focus.data(),up.data(),.5f,1.f);
        require(eye(lock.data(),out.data(),focus.data(),up.data(),.5f,1.f)==out.data()&&out==expected,"sari eye changed");
        require(camera_outfit::gate_calls==count+1,"sari eye repeated actor walk");
    };
    check_sari_callbacks();
    put(player,0x170,std::uint32_t{0x12345678});begin(lock.data());
    require(scalar(lock.data(),0x500)==.5f,"another valid outfit lost the chosen camera");
    put(player,0x170,std::uint32_t{0});begin(lock.data());
    require(scalar(lock.data(),0x500)==.17f,"missing actor type received a custom camera");
    put(player,0x170,camera_outfit::western_chloe_type);
    put(player,0xBC,generation+1);begin(lock.data());
    require(scalar(lock.data(),0x500)==.17f,"stale current player received a custom camera");
    put(player,0xBC,generation);
    runtime.request_outfit_gate(false);
    put(player,0x170,std::uint32_t{0x1AF14BC6});begin(lock.data());
    require(scalar(lock.data(),0x500)==.5f,"turning off outfit gate did not restore requested camera");
    player=original_player;runtime.request_outfit_gate(false);
    ledge=original_ledge;
    const auto queries_before_follow=mapping_queries;
    auto follow=[&](auto &controller){Vector out{};require(focus_callback(controller.data(),out.data(),&focus_other,up.data(),&focus_anchor)==out.data(),"focus return lost");return out;};
    for(unsigned i=0;i<1000;++i)
    {
        const auto followed=follow(ledge);
        approximately(followed[1]-focus[1],.6f,.00001f,"hips do not move focus proportionally");
        require(followed[0]==focus[0]&&followed[2]==focus[2]&&followed[3]==focus[3],"follow changed horizontal framing or vector payload");
    }
    require(ledge==original_ledge&&world==original_world&&player==original_player&&data==original_data&&locators==original_locators,"hip follow mutated owned state");
    require(mapping_queries==queries_before_follow,"hip follow queried memory map");
    // The same corrected focus reaches both native curves, preserving their
    // relative direction, radius, manual arc and native collision input.
    const auto followed=follow(ledge);
    for(float arc:{0.f,.5f,1.f})
    {
        const auto saved_focus=focus;Vector eye_before{},target_before{},eye_after{},target_after{};
        eye(ledge.data(),eye_before.data(),focus.data(),rear.data(),arc,1.f);
        target(ledge.data(),target_before.data(),focus.data(),rear.data(),arc,up.data());
        focus=followed;
        eye(ledge.data(),eye_after.data(),focus.data(),rear.data(),arc,1.f);
        target(ledge.data(),target_after.data(),focus.data(),rear.data(),arc,up.data());
        focus=saved_focus;
        approximately(eye_after[1]-eye_before[1],.6f,.00001f,"eye did not track hip shift");
        approximately(target_after[1]-target_before[1],.6f,.00001f,"target did not track hip shift");
        for(unsigned i=0;i<3;++i)approximately(target_after[i]-eye_after[i],target_before[i]-eye_before[i],.00001f,"follow changed manual view angle");
    }
    auto unchanged_follow=[&]{require(follow(ledge)==focus,"invalid or unavailable follow should preserve native focus");};
    runtime.request_ledge(false,false);unchanged_follow();runtime.request_ledge(true,false);
    require(follow(lock)==focus&&follow(other)==focus,"hip following escaped ledge scope");
    put(ledge,0x128,std::uint32_t{1});unchanged_follow();put(ledge,0x128,std::uint32_t{0});
    put(player,0xBC,generation+1);unchanged_follow();put(player,0xBC,generation);
    put(player,0x170,std::uint32_t{0});unchanged_follow();player=original_player;
    put(locators,4,std::uint32_t{129});unchanged_follow();locators=original_locators;
    put(data,0xF8,static_cast<void *>(nullptr));unchanged_follow();data=original_data;
    put(data,0x110,std::uintptr_t{1});unchanged_follow(); // Pending bone has no published bit.
    put(data,0x70,std::uint64_t{8});approximately(follow(ledge)[1]-focus[1],.6f,.00001f,"published bone ignored");data=original_data;
    put(locator_records,48+0x24,std::int16_t{-1});unchanged_follow();put(locator_records,48+0x24,std::int16_t{3});
    put(locator_records,48,0.1f);unchanged_follow();put(locator_records,48,0.f);
    for(float invalid:{NAN,INFINITY,1000000.f}){hips[1]=invalid;put(world,96,hips);unchanged_follow();}
    world=original_world;hips=ledge_follow::field<Vector>(world.data(),96);
    hips[0]+=5.f;put(world,96,hips);unchanged_follow();world=original_world;
    number(ledge.data()+0x5C0,yaw_minimum,-30.f);unchanged_follow();ledge=original_ledge;
    setup(ledge.data(),0x298E820,ledge_hang_settings);
    approximately(follow(ledge)[1]-focus[1],.6f,.00001f,"hanging controller did not follow");ledge=original_ledge;
    for(float distance:{-5.f,-2.f,0.f,1.f,3.f})
    {
        Vector candidate=focus,pelvis=focus;pelvis[1]+=distance;
        require(ledge_follow::adjust(candidate,pelvis),"valid vertical follow rejected");
        require(candidate[1]-focus[1]<=ledge_follow::maximum_shift+.000001f&&
            candidate[1]-focus[1]>=-ledge_follow::maximum_downward_shift-.000001f,"vertical shift exceeded bound");
    }
    // Unsupported hangs can inherit an elevated native focus. Large upward
    // errors must settle on the hips without changing the accepted small-error
    // and upward tracking policy, or accumulating motion across arc candidates.
    for(float error:{-3.f,-2.f,-1.f,-.85f,-.55f,-.25f,-.1f,0.f,.25f,1.f,3.f})
    {
        Vector native_focus=focus,pelvis=focus;
        pelvis[1]=focus[1]+ledge_target_height+error;
        auto corrected=native_focus;
        require(ledge_follow::adjust(corrected,pelvis),"high-focus correction rejected valid data");
        const float shift=corrected[1]-native_focus[1];
        if(error>=-.25f)approximately(shift,std::clamp(.6f*error,-1.25f,1.25f),.00001f,"accepted near-hip follow changed");
        if(error<=-.85f)approximately(shift,std::max(error,-2.25f),.00001f,"high native focus retained hand-level bias");
        require(shift*error>=0.f&&std::abs(shift)<=std::abs(error)+.00001f,"focus overshot hips");
        for(unsigned i:{0u,2u,3u})require(corrected[i]==native_focus[i],"high-focus correction moved horizontal frame");
        for(unsigned i=0;i<16;++i)
        {
            auto candidate=native_focus;ledge_follow::adjust(candidate,pelvis);
            require(candidate==corrected,"inverse-arc evaluation count changed high-focus response");
        }
    }
    // No abrupt jump at either end of the transition band.
    for(float boundary:{-.25f,-.85f})
    {
        Vector below=focus,above=focus,pelvis=focus;
        pelvis[1]=focus[1]+ledge_target_height+boundary-.0001f;ledge_follow::adjust(below,pelvis);
        pelvis[1]=focus[1]+ledge_target_height+boundary+.0001f;ledge_follow::adjust(above,pelvis);
        require(std::abs(above[1]-below[1])<.001f,"high-focus response jumps at threshold");
    }
    // Replay every jump/drop/roll entry through the real native callback
    // adapter, including its owner reader and shared eye/target direction.
    std::array<std::byte,32> machine{},state_object{},descriptor{};
    put(player,0xC0,machine.data());put(machine,0,state_object.data());put(state_object,0x10,descriptor.data());
    entry_test_clock=true;
    const auto interpolate=[](const Vector &a,const Vector &b,float t){
        const float aa=std::atan2(a[0],a[2]),bb=std::atan2(b[0],b[2]);
        const float angle=aa+ledge_entry::wrap(bb-aa)*t;
        return Vector{std::sin(angle),0,std::cos(angle),0};};
    for(int fps:{30,60,120,144})for(unsigned id=0;id<ledge_fixture::entry_count;++id)
    {
        std::vector<ledge_fixture::Row> rows;
        for(const auto &row:ledge_fixture::entries)if(row.entry==id)rows.push_back(row);
        require(rows.size()>20,"recorded ledge entry is incomplete");
        ledge=original_ledge;put(ledge,0xBC,std::uint32_t{2000+id});
        runtime.request_ledge(true,false);entry_test_seconds=10;begin(ledge.data());
        ledge_entry::Transition policy;policy.arm(10);
        float previous=0;bool corrected=false;
        const auto before_queries=mapping_queries;
        for(int frame=0;frame<=2*fps;++frame)
        {
            const double elapsed=static_cast<double>(frame)/fps;
            const auto next=std::upper_bound(rows.begin(),rows.end(),elapsed,[](double t,const auto &r){return t<r.seconds;});
            const auto &a=next==rows.begin()?rows.front():*(next-1);
            const auto &b=next==rows.end()?rows.back():*next;
            const float t=b.seconds>a.seconds?static_cast<float>((elapsed-a.seconds)/(b.seconds-a.seconds)):0;
            const auto forward=interpolate(a.forward,b.forward,t),native=interpolate(a.back,b.back,t);
            entry_test_seconds=10+elapsed;
            put(data,0x1E0,forward);put(descriptor,0x18,a.hanging?std::uint32_t{0xD69DCC37}:std::uint32_t{0xC82CC954});
            put(ledge,0x330,native);
            policy.update(entry_test_seconds,a.hanging,forward,native);follow(ledge);
            // Native curve searches must all see one identical transformation.
            Vector expected=native;policy.apply(expected);Vector rotated{};orbit(expected,Activity::ledge,View::rear_quarter,rotated);
            for(int candidate=0;candidate<17;++candidate)
            {
                Vector actual{};eye(ledge.data(),actual.data(),focus.data(),native.data(),.5f,1.f);
                for(unsigned axis:{0u,2u})approximately(actual[axis],focus[axis]+rotated[axis]*ledge_radius,.0001f,"entry adapter disagrees across curve candidates");
            }
            require(std::abs(policy.angle()-previous)<=11.f/fps,"entry correction has an abrupt step");
            previous=policy.angle();corrected|=std::abs(previous)>.1f;
        }
        // Entry 7 (roll capture, generation 149841) is the good rear-entry
        // control: settled facing 10 degrees, native back -165 degrees.
        require(corrected!=(id==7),"recorded entry hemisphere handled incorrectly");
        require(!policy.pending(),"entry correction did not finish efficiently");
        require(mapping_queries==before_queries,"entry callback introduced a heap query");
        Vector migrated{},retained{};
        const auto back=ledge_follow::field<Vector>(ledge.data(),0x330);
        eye(ledge.data(),retained.data(),focus.data(),back.data(),.5f,1.f);
        std::thread migrated_worker([&]{follow(ledge);eye(ledge.data(),migrated.data(),focus.data(),back.data(),.5f,1.f);});
        migrated_worker.join();
        require(migrated==retained,"worker handoff lost recorded ledge entry correction");
        // Pan all the way around after settling. Neither the pan nor the actor
        // turning again may trigger further centering for this activation.
        const float settled=policy.angle();
        for(int degree=-180;degree<=180;degree+=10)
        {
            const float rad=degree*.01745329252f;
            Vector native{std::sin(rad),0,std::cos(rad),0};
            entry_test_seconds+=.02;put(ledge,0x330,native);follow(ledge);
            Vector actual{},expected=native;policy.apply(expected);Vector rotated{};orbit(expected,Activity::ledge,View::rear_quarter,rotated);
            eye(ledge.data(),actual.data(),focus.data(),native.data(),.5f,1.f);
            for(unsigned axis:{0u,2u})approximately(actual[axis],focus[axis]+rotated[axis]*ledge_radius,.0001f,"entry correction fought manual panning");
            require(policy.angle()==settled,"finished policy rearmed");
        }
        auto copy=ledge;Vector copy_eye{};eye(copy.data(),copy_eye.data(),focus.data(),rear.data(),.5f,1.f);
        Vector unseeded{};orbit(rear,Activity::ledge,View::rear_quarter,unseeded);
        approximately(copy_eye[0],focus[0]+unseeded[0]*ledge_radius,.0001f,"copied controller inherited an entry seed");
    }
    for(const Vector back:{Vector{0,0,-1,0},Vector{1,0,0,0}})
    {
        ledge_entry::Transition accepted;accepted.arm(0);
        for(int i=0;i<300;++i)accepted.update(i/120.,true,Vector{0,0,1,0},back);
        require(accepted.angle()==0&&!accepted.pending(),"accepted rear/side entry changed");
    }
    entry_test_clock=false;
    // Switch an already active native camera without rereading its settings or
    // resetting pan. All baseline fields return exactly; repeated queries cannot drift.
    runtime.request(true,false);runtime.request_ledge(true,false,40);runtime.request_outfit_gate(false);
    for(auto *controller:{lock.data(),ledge.data()})
    {
        const std::uint32_t generation=123456;std::memcpy(controller+0xBC,&generation,4);
        runtime.request_weight(1);begin(controller);
        const auto arc_before=scalar(controller,0x500);
        std::array<std::byte,settings_prefix_size> custom{},native{};
        std::memcpy(custom.data(),controller+0x5C0,custom.size());native_reader(controller,native.data(),0,123);
        const auto queries=mapping_queries;
        for(float weight:{.75f,.5f,.25f,0.f,0.f,.5f,1.f})
        {
            runtime.request_weight(weight);
            Vector value{};
            focus_callback(controller,value.data(),&focus_other,up.data(),&focus_anchor);
            for(std::size_t at=0x64;at<=0xC8;at+=4)
                approximately(scalar(controller+0x5C0,at),scalar(native.data(),at)+(scalar(custom.data(),at)-scalar(native.data(),at))*weight,.00001f,"active curve blend or native restoration");
            require(scalar(controller,0x500)==arc_before,"camera switch reset manual pan");
            if(weight==0)
            {
                Vector expected{},actual{};
                native_eye(controller,expected.data(),focus.data(),rear.data(),.5f,1.f);
                eye(controller,actual.data(),focus.data(),rear.data(),.5f,1.f);
                require(actual==expected,"standard eye still uses modded orbit");
                native_target(controller,expected.data(),focus.data(),rear.data(),.5f,up.data());
                target(controller,actual.data(),focus.data(),rear.data(),.5f,up.data());
                require(actual==expected,"standard target still uses modded offset");
            }
        }
        require(mapping_queries==queries,"camera switching queried the Windows heap");
    }
    runtime.request_weight(1);
    std::cout<<mode<<": "<<checks<<" checks passed\n";
}
