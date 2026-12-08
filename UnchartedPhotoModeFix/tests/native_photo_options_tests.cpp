#include "../src/native_photo_options.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace native_photo_options;
static unsigned checks=0;
static void require(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
template<class T> static void put(std::uintptr_t address,const T &value)
{std::memcpy(reinterpret_cast<void *>(address),&value,sizeof(value));}
template<class T> static T get(std::uintptr_t address)
{T value{};std::memcpy(&value,reinterpret_cast<void *>(address),sizeof(value));return value;}
static bool close_float(float a,float b){return std::fabs(a-b)<0.001f;}
static int received_mode=-1,received_phase=-1;
static bool original_visibility(void *,const NpcVisibility::Context *c)
{received_mode=c->mode;received_phase=c->phase;return true;}
namespace native_photo_options
{
struct TestAccess
{
    static void bind(Runtime &r,std::uintptr_t base)
    {
        r.localize_=[](void *,std::uint32_t)->const char *{return "Native choice";};
        r.visibility_.installed_=true;r.visibility_.base_=base;
        r.visibility_.original_=original_visibility;NpcVisibility::instance_=&r.visibility_;
    }
    static bool visibility(void *actor,const NpcVisibility::Context &c){return NpcVisibility::hook(actor,&c);}
};
}
int main()
{
    namespace camera=native_photo_camera;
    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,camera::layout::image_size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(base!=0,"isolated image allocated");
    std::array<std::uint8_t,0x200> manager{},level{},resource{},player{},slot{};
    std::array<std::uint8_t,0x700> config{};
    std::array<std::uint8_t,128> filters{},frames{};
    std::array<char,256> name{};std::strcpy(name.data(),"photo-options-fixture");
    const auto ptr=[](auto &x){return reinterpret_cast<std::uintptr_t>(x.data());};
    for(const auto &g:camera::layout::guards)std::memcpy(reinterpret_cast<void *>(base+g.rva),g.bytes.data(),g.size);
    for(const auto &g:layout::guards)std::memcpy(reinterpret_cast<void *>(base+g.rva),g.bytes.data(),g.size);
    put(base+camera::layout::photo,base+0x2A044D0);
    put(base+camera::layout::level_manager,ptr(manager));
    put(ptr(manager)+0x170,ptr(level));put(ptr(manager)+0x178,0);
    put(ptr(level),ptr(name));put(ptr(level)+8,0x7A049211u);
    put(base+camera::layout::active,std::uint8_t{1});
    put(base+camera::layout::fov,camera::SmoothValue{85,85,90,0});
    put(base+camera::layout::roll,camera::SmoothValue{});put(base+camera::layout::projection_fov,85.0f);
    put(base+camera::layout::config_ref,camera::AssetReference{ptr(config),ptr(resource),3,0x9353ED16});
    put(ptr(resource)+0x58,3u);put(ptr(config)+0x5F4,20.0f);put(ptr(config)+0x5F8,100.04f);
    put(ptr(config)+0x448,3u);put(ptr(config)+0x450,ptr(filters));
    put(ptr(config)+0x418,4u);put(ptr(config)+0x420,ptr(frames));
    put(base+camera::layout::photo+0x85,std::uint8_t{1});put(base+camera::layout::photo+0x96,std::uint8_t{1});
    put(base+0x3EC292C,camera::SmoothValue{5,5,5,0});
    put(base+0x3EC293C,camera::SmoothValue{0.4f,0.4f,0.4f,0});
    put(base+0x3EEBE80,ptr(slot));put(base+0x3EEBE88,7u);put(ptr(slot)+8,ptr(player));put(ptr(player)+0xBC,7u);
    Runtime runtime;
    require(!runtime.initialize(base,camera::layout::image_size,false),"unsupported host refused");
    require(runtime.initialize(base,camera::layout::image_size,true),"guarded fixture initializes");
    TestAccess::bind(runtime,base);
    runtime.synchronize_after_original();require(!runtime.snapshot().available,"foreign thread cannot acquire a session");
    const auto before=[&]{native_photo_callback::Scope s(native_photo_callback::Kind::update);runtime.synchronize_before_original();};
    const auto after=[&]{native_photo_callback::Scope s(native_photo_callback::Kind::update);runtime.synchronize_after_original();};
    after();auto state=runtime.snapshot();const auto epoch=state.epoch;
    require(state.available&&state.frames==4&&state.filters==3,"native session and catalogue bounds observed");
    require(state.maximum[index(Field::hide)]==6,"NPC-only choice included when guarded hook is installed");
    require(!runtime.request(Field::frame,4,epoch)&&!runtime.request(Field::filter,3,epoch),"out-of-table choices rejected");
    require(!runtime.request(Field::distance,0,epoch)&&!runtime.request(Field::dof,0.5f,epoch),"invalid focus and fractional switch rejected");
    require(!runtime.request(Field::blur,std::numeric_limits<float>::quiet_NaN(),epoch),"nonfinite control rejected");
    require(!runtime.request(Field::grain,10,epoch+1),"stale UI epoch rejected");
    require(runtime.request(Field::distance,1.5f,epoch)&&runtime.request(Field::blur,80,epoch)&&runtime.request(Field::dof,1,epoch),"independent requests coalesce");
    require(get<float>(base+0x3EC2930)==5&&get<std::uint8_t>(base+0x3EC2919)==0,"UI requests never write native controls");
    runtime.synchronize_before_original();require(get<float>(base+0x3EC2930)==5,"foreign worker cannot commit requests");
    before();after();
    require(get<camera::SmoothValue>(base+0x3EC292C)==camera::SmoothValue{1.5f,1.5f,5,0},"focus commits immediately and preserves entry default");
    require(close_float(get<float>(base+0x3EC2940),0.8f)&&get<int>(base+0x3EC294C)==15&&get<int>(base+0x3EC2950)==80,"native focus/intensity units and menu indices agree");
    require(get<std::uint8_t>(base+0x3EC2919)==1,"DOF toggle reaches native selector");
    for(auto f:{Field::exposure,Field::chromatic,Field::sharpness,Field::saturation})require(runtime.request(f,150,epoch),"request image effect");
    require(runtime.request(Field::vignette_size,130,epoch)&&runtime.request(Field::motion_blur,60,epoch),"request vignette and motion blur");
    before();after();
    require(close_float(get<float>(base+0x3EC2910),0.75f)&&get<int>(base+0x3EC290C)==150&&get<std::uint8_t>(base+0x3FE0F1C)==1,"exposure publishes paired value and dirty flag");
    require(close_float(get<float>(base+0x3EC29C4),0.25f)&&get<int>(base+0x3EC29C0)==150,"native inverted saturation convention respected");
    require(close_float(get<float>(base+0x3EC2994),0.65f)&&get<float>(base+0x3EC2998)==130,"vignette menu index is float, not int bits");
    require(close_float(get<float>(base+0x3FE0F24),0.6f)&&get<std::uint8_t>(base+0x3FE0F1D)==1,"motion blur native pair kept coherent");
    require(runtime.request_reset(Field::exposure,epoch),"individual reset queued");before();after();
    require(close_float(get<float>(base+0x3EC2910),0)&&close_float(get<float>(base+0x3EC29C4),0.25f)&&get<std::uint8_t>(base+0x3EC2918)==1,"single reset restores exposure without changing saturation");
    require(!runtime.request_reset(Field::count,epoch)&&!runtime.request_reset(Field::grain,epoch+1),"individual reset rejects invalid field and stale session");
    require(runtime.request(Field::hide,6,epoch),"request hide all NPCs");before();after();
    require(get<int>(base+0x3EC2598)==5&&runtime.snapshot().values[index(Field::hide)]==6,"custom choice uses valid native hide-all selector");
    NpcVisibility::Context c{5,0,0,{},0};
    require(TestAccess::visibility(player.data(),c)&&received_mode==0&&c.mode==5,"only player gets copied show context; caller context is untouched");
    require(TestAccess::visibility(resource.data(),c)&&received_mode==5,"NPC keeps native hide-all path");
    c.phase=2;require(TestAccess::visibility(player.data(),c)&&received_mode==5&&received_phase==2,"native restoration phase forwarded unchanged");c.phase=0;
    std::array<std::uint8_t,0x500> hair{};
    put(ptr(hair),base+0x2BAF780);put(ptr(hair)+0x38,0xE5A1DFE0u);
    put(ptr(hair)+0x4E0,ptr(slot));put(ptr(hair)+0x4E8,7u);
    TestAccess::visibility(hair.data(),c);require(received_mode==0,"Chloe's owned hair/cloth keeps native show path");
    put(ptr(hair)+0x4E8,8u);TestAccess::visibility(hair.data(),c);require(received_mode==5,"different cloth owner generation is not exempt");
    put(ptr(hair)+0x4E8,7u);put(ptr(hair),base+0x2BAF781);TestAccess::visibility(hair.data(),c);require(received_mode==5,"unrecognized process does not use cloth offsets");
    put(ptr(player)+0xBC,8u);TestAccess::visibility(player.data(),c);require(received_mode==0,"stale player owner fails visible during transitions");put(ptr(player)+0xBC,7u);
    require(runtime.request(Field::hide,0,epoch),"request show everyone");before();after();TestAccess::visibility(player.data(),c);
    require(received_mode==5&&get<int>(base+0x3EC2598)==0,"turning off custom mode restores original callback semantics");
    const auto old=get<std::array<std::byte,0x450>>(base+0x3EC2598);
    require(runtime.request(Field::grain,40,epoch),"request before write protection");
    DWORD previous=0,ignored=0;const auto page=(base+0x3EC2598)&~std::uintptr_t{4095};
    require(VirtualProtect(reinterpret_cast<void *>(page),4096,PAGE_READONLY,&previous)!=0,"protect native fixture page");
    before();require(runtime.snapshot().write_blocked&&old==get<std::array<std::byte,0x450>>(base+0x3EC2598),"failed preflight leaves all fields intact");
    VirtualProtect(reinterpret_cast<void *>(page),4096,previous,&ignored);
    require(runtime.request(Field::grain,70,epoch),"request before level transition");put(ptr(manager)+0x178,1);before();
    require(get<float>(base+0x3EC2904)==0&&runtime.snapshot().epoch!=epoch,"level transition discards stale pending edit");
    state=runtime.snapshot();require(runtime.request(Field::grain,20,state.epoch),"new context accepts request");
    put(base+camera::layout::active,std::uint8_t{0});before();require(!runtime.snapshot().available&&get<float>(base+0x3EC2904)==0,"exit cannot commit old edits");
    put(base+camera::layout::active,std::uint8_t{1});after();state=runtime.snapshot();
    std::thread ui([&]{for(int i=0;i<1000;++i)runtime.request(Field::grain,float(i%101),state.epoch);});
    for(int i=0;i<100;++i){before();after();}ui.join();before();after();
    require(close_float(runtime.snapshot().values[index(Field::grain)],90),"concurrent snapshots and requests remain coherent");
    require(runtime.request_reset(state.epoch),"entry settings reset queued");before();after();
    require(close_float(runtime.snapshot().values[index(Field::grain)],0),"reset restores current session entry settings");
    runtime.invalidate();require(!runtime.snapshot().available,"exit drops publication");
    for(const auto &g:layout::guards)
    {
        auto *byte=reinterpret_cast<std::uint8_t *>(base+g.rva);*byte^=1;
        require(!runtime.initialize(base,camera::layout::image_size,true),"changed native instruction rejected");*byte^=1;
    }
    VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
    std::printf("Photo options: %u isolated behaviour checks passed\n",checks);
}
