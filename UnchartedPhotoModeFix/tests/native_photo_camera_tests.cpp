#include "../src/native_photo_camera.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace native_photo_camera;
static unsigned checks=0;
static void require(bool value,const char *message)
{
    ++checks;
    if (!value) { std::fprintf(stderr,"FAIL: %s\n",message); std::exit(1); }
}
template<class T> static void put(std::uintptr_t address,const T &value)
{ std::memcpy(reinterpret_cast<void *>(address),&value,sizeof(value)); }

int main()
{
    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,layout::image_size,
        MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(base!=0,"isolated synthetic game image allocated");
    std::array<std::uint8_t,0x200> manager{},level{},resource{};
    std::array<std::uint8_t,0x600> config{};
    std::array<char,256> name{};
    std::strcpy(name.data(),"rgn-world-rural-intro-1");
    const auto ptr=[](auto &x) { return reinterpret_cast<std::uintptr_t>(x.data()); };
    for (const auto &guard:layout::guards)
        std::memcpy(reinterpret_cast<void *>(base+guard.rva),guard.bytes.data(),guard.size);
    put(base+layout::level_manager,ptr(manager));
    put(ptr(manager)+0x170,ptr(level)); put(ptr(manager)+0x178,std::int32_t{0});
    put(ptr(level),ptr(name)); put(ptr(level)+8,std::uint32_t{0x7A049211});
    put(base+layout::active,std::uint8_t{1});
    put(base+layout::fov,SmoothValue{85,86,90,2});
    put(base+layout::roll,SmoothValue{10,11,12,3});
    put(base+layout::projection_fov,85.0f);
    put(base+layout::config_ref,AssetReference{ptr(config),ptr(resource),3,0x9353ED16});
    put(ptr(resource)+0x58,std::uint32_t{3});
    put(ptr(config)+0x5F4,20.0f); put(ptr(config)+0x5F8,100.04f);
    put(base+layout::photo+0x95,std::uint8_t{1});
    put(base+layout::photo+0x85,std::uint8_t{1});
    put(base+layout::photo+0x96,std::uint8_t{1});
    Runtime runtime;
    require(!runtime.initialize(base,layout::image_size,false),"host SHA verification mandatory");
    require(!runtime.initialize(base,layout::image_size-1,true),"wrong image size rejected");
    require(runtime.initialize(base,layout::image_size,true),"exact guarded fixture accepted");
    Snapshot original{};
    require(runtime.read(original),"read complete stable lens/location");
    require(std::strcmp(original.level.name.data(),name.data())==0,"exact level name preserved");
    require(original.minimum_fov==20 && original.maximum_fov==90,"native limited max uses entry FOV");
    require(original.fov.current==85 && original.roll.current==10,"visible values retained separately from targets");
    require(runtime.same_context(original),"current context matches");
    require(!runtime.validate_restore_lens(original,91,0),"native effective max enforced");
    require(!runtime.restore_lens(original,19,0),"below native min rejected");
    require(!runtime.restore_lens(original,std::numeric_limits<float>::quiet_NaN(),0),"NaN FOV rejected");
    require(!runtime.restore_lens(original,50,std::numeric_limits<float>::infinity()),"infinite roll rejected");
    Snapshot after{};require(runtime.read(after) && after==original,"failed operations are write-free");
    require(runtime.validate_restore_lens(original,50,725),"finite wrapped request validated without writes");
    require(runtime.read(after) && after==original,"validation itself performs no writes");
    require(runtime.restore_lens(original,50,725),"isolated lens restore succeeds");
    require(runtime.read(after),"restored fields readable");
    require(after.fov==SmoothValue{50,50,90,0},"both FOV values and velocity updated; entry default unchanged");
    require(after.roll==SmoothValue{5,5,12,0},"roll normalized; entry default unchanged");
    require(after.projection_fov==50,"same-frame projection receives restored FOV");
    require(after.level==original.level && after.config==original.config,"location/config preserved");
    for (const float angle:{-1080.0f,-540.0f,-180.0f,-1.0f,0.0f,179.0f,180.0f,540.0f,1080.0f})
    { const float value=wrap_roll(angle);require(value>=-180 && value<180,"roll canonical interval"); }
    put(base+layout::photo+0x84,std::uint8_t{1});
    require(!runtime.same_context(after),"mode/bounds change invalidates saved observation");
    require(runtime.read(after) && after.maximum_fov==100.04f,"native free-camera max uses config");
    require(runtime.restore_lens(after,100.04f,-181),"native maximum accepted inclusively");
    put(ptr(manager)+0x178,std::int32_t{1});
    require(!runtime.same_context(after),"stage transition invalidates in-flight request without changing persistent name");
    require(runtime.read(after),"new stage readable");
    require(std::strcmp(after.level.name.data(),original.level.name.data())==0,"stage never added to persistent name");
    put(ptr(resource)+0x58,std::uint32_t{4});
    require(!runtime.read(after),"stale native asset generation rejected without resolver calls");
    put(ptr(resource)+0x58,std::uint32_t{3});
    put(base+layout::active,std::uint8_t{0});
    require(!runtime.read(after) && !runtime.restore_lens(original,50,0),"Photo exit blocks reads/restores");
    put(base+layout::active,std::uint8_t{1});
    name.fill('a');require(!runtime.read(after),"unterminated identifier rejected");
    std::strcpy(name.data(),"rgn-world-rural-intro-1");name[2]='\n';
    require(!runtime.read(after),"control characters rejected");
    name[2]='n';put(ptr(config)+0x5F4,std::numeric_limits<float>::quiet_NaN());
    require(!runtime.read(after),"nonfinite config rejected");put(ptr(config)+0x5F4,20.0f);
    require(runtime.read(after),"fixture restored");
    DWORD old=0;
    const auto projection_page=(base+layout::projection_fov)&~std::uintptr_t{4095};
    require(VirtualProtect(reinterpret_cast<void *>(projection_page),4096,PAGE_READONLY,&old)!=0,"protect isolated projection page");
    require(!runtime.restore_lens(after,60,15),"non-writable projection rejects whole view");
    Snapshot unchanged{};
    require(runtime.read(unchanged) && unchanged==after,"projection preflight fails before any lens field changes");
    DWORD ignored=0;VirtualProtect(reinterpret_cast<void *>(projection_page),4096,old,&ignored);
    put(base+layout::photo+0x85,std::uint8_t{0});
    require(!runtime.same_context(after),"projection ownership change invalidates observation even with unchanged clamp bounds");
    require(!runtime.restore_lens(after,60,0),"stale enabled observation cannot write global projection");
    require(runtime.read(after) && !after.owns_projection(),"disabled projection observed independently of clamp flags");
    require(!runtime.restore_lens(after,60,0),"unavailable changed zoom rejects entire restore");
    require(runtime.read(unchanged) && unchanged==after,"unavailable zoom rejection changes no fields");
    const float preserved_projection=after.projection_fov;
    require(runtime.restore_lens(after,after.fov.current,30),"unchanged zoom allows angle/position restoration when projection is unavailable");
    require(runtime.read(after) && after.projection_fov==preserved_projection && after.roll.current==30,"disabled native projection scalar preserved");
    put(base+layout::photo+0x85,std::uint8_t{1});
    put(base+layout::photo+0x96,std::uint8_t{0});
    require(runtime.read(after) && !after.owns_projection(),"native FOV disabled blocks ownership");
    put(base+layout::photo+0x96,std::uint8_t{1});
    put(base+layout::photo+0x561,std::uint8_t{1});
    require(runtime.read(after) && !after.owns_projection(),"limited Photo blocks ownership");
    put(base+layout::photo+0x561,std::uint8_t{0});
    require(runtime.read(after),"enabled fixture restored");
    const auto page=(base+layout::fov)&~std::uintptr_t{4095};
    require(VirtualProtect(reinterpret_cast<void *>(page),4096,PAGE_READONLY,&old)!=0,"protect isolated target page");
    require(!runtime.restore_lens(after,50,0),"non-writable lens page rejected before any store");
    VirtualProtect(reinterpret_cast<void *>(page),4096,old,&ignored);
    *reinterpret_cast<std::uint8_t *>(base+layout::guards[0].rva)^=1;
    require(!runtime.initialize(base,layout::image_size,true),"changed native instruction guard fails closed");
    require(!runtime.read(after),"failed initialization disables old adapter");
    VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
    std::printf("Native Photo camera: %u isolated checks passed\n",checks);
}
