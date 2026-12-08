#include "../src/native_aiming_hud.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
namespace
{
unsigned checks=0,created=0,removed=0,activated=0,disabled=0,fail_create=0,fail_enable=0;
double fixture_alpha=1;bool fixture_aim=false;unsigned aim_reads=0;
int fixture_movie=0;
void *fixture_root(void *movie){return movie;}
int fixture_name(void *,void *,const char *){return 1;}
int fixture_get(void *,std::uint32_t,void *,double *out){*out=fixture_alpha;return 0;}
int fixture_set(void *,std::uint32_t,void *,double value){fixture_alpha=value;return 1;}
bool fixture_is_aiming(int){++aim_reads;return fixture_aim;}
std::uintptr_t fixture_tick(void *){return 7;}
void *fixture_property(void *,void *out,const char *,const void *){return out;}
void fixture_destroy(void *){}
void require(bool result,const char *why){++checks;if(!result){std::cerr<<why<<'\n';std::exit(1);}}
void copy_rva(const std::vector<char> &file,std::byte *image,unsigned rva,unsigned length)
{
    const auto *dos=reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data());
    const auto *nt=reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data()+dos->e_lfanew);
    auto *section=IMAGE_FIRST_SECTION(nt);
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i,++section)
        if(rva>=section->VirtualAddress&&rva-section->VirtualAddress+length<=section->SizeOfRawData)
        {const auto offset=section->PointerToRawData+rva-section->VirtualAddress;require(offset+length<=file.size(),"fixture bounds");
            std::memcpy(image+rva,file.data()+offset,length);return;}
    require(false,"fixture section missing");
}
}
namespace aiming_hud
{
// Exercise actual adapter routing, not only the scalar opacity helper.
struct RuntimeTestAccess
{
    static void lifecycle(Runtime &runtime)
    {
        runtime.api_={fixture_root,fixture_name,fixture_get,fixture_set};
        runtime.is_aiming_=fixture_is_aiming;runtime.original_tick_=fixture_tick;
        runtime.original_property_=fixture_property;runtime.original_destroy_=fixture_destroy;
        std::array<std::byte,0xB8> context{};void *movie=&fixture_movie;
        std::memcpy(context.data()+0xB0,&movie,sizeof movie);
        runtime.request(false);runtime.request_opacity(100);
        Runtime::property(context.data(),nullptr,"weaponHud.colorUpdateDelta",nullptr);
        require(runtime.known_movie_.load()==movie,"disabled initialization was not learned");
        runtime.request(true);runtime.request_opacity(64);
        runtime.update_movie(movie,1000);
        require(fixture_alpha==1&&aim_reads==1,"un-aimed HUD changed");
        // Reproduce the real bug: no more property events for five minutes,
        // followed by aiming. The previous snapshot stayed false and expired.
        fixture_aim=true;runtime.update_movie(movie,301000);
        require(fixture_alpha==.64&&runtime.updates()==1,"initialization snapshot prevented later aiming");
        runtime.update_movie(movie,301010);
        require(fixture_alpha==.64&&aim_reads==2,"catch-up Tick repeated aim query or compounded fade");
        fixture_aim=false;runtime.update_movie(movie,301060);
        require(fixture_alpha==1&&aim_reads==3,"release aim did not restore HUD");
        fixture_aim=true;runtime.request_opacity(0);runtime.update_movie(movie,301120);
        require(fixture_alpha==0,"zero slider failed during active aim");
        runtime.request(false);runtime.update_movie(movie,301121);
        require(fixture_alpha==1,"disable did not restore HUD");
        runtime.request(true);runtime.update_movie(movie,301180);
        Runtime::destroy_movie(movie);fixture_alpha=1;
        runtime.update_movie(movie,301240);
        require(fixture_alpha==1&&!runtime.known_movie_.load(),"destroyed movie identity survived reuse");
        Runtime::property(context.data(),nullptr,"weaponHud.colorUpdateDelta",nullptr);
        runtime.update_movie(movie,301300);
        require(fixture_alpha==0,"new movie initialization did not recover fade");
        runtime.request(false);runtime.request_opacity(100);runtime.observe_motion(true);
        const auto clock=GetTickCount64();runtime.last_aim_sample_=0;
        fixture_aim=true;runtime.update_movie(movie,clock);
        require(runtime.motion_aiming() && fixture_alpha==1,"physics lost aim with HUD fading off");
        runtime.last_aim_sample_=0;fixture_aim=false;runtime.update_movie(movie,clock);
        require(!runtime.motion_aiming(),"running could reuse the previous aiming sample");
        runtime.last_motion_aim_.store(clock-181);
        require(!runtime.motion_aiming(),"stale UI sample could enable recoil");

    }
};
}
MH_STATUS WINAPI MH_Initialize(){return MH_OK;}
MH_STATUS WINAPI MH_CreateHook(void *address,void *,void **original)
{if(++created==fail_create)return MH_ERROR_MEMORY_ALLOC;*original=address;return MH_OK;}
MH_STATUS WINAPI MH_RemoveHook(void *){++removed;return MH_OK;}
MH_STATUS WINAPI MH_EnableHook(void *){return ++activated==fail_enable?MH_ERROR_MEMORY_PROTECT:MH_OK;}
MH_STATUS WINAPI MH_DisableHook(void *){++disabled;return MH_OK;}
int main(int argc,char **argv)
{
    require(argc==4,"mode, original game and Iggy DLL required");const std::string mode=argv[1];
    std::ifstream stream(argv[2],std::ios::binary);const std::vector<char> file{std::istreambuf_iterator<char>(stream),{}};
    require(file.size()>1024&&file[0]=='M',"game fixture missing");
    constexpr auto size=0x25D8000;
    auto *image=static_cast<std::byte *>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(image!=nullptr,"fixture allocation failed");
    for(auto rva:{0x199D3B0,0x10E2950,0x199BF2B})copy_rva(file,image,rva,24);
    auto library=LoadLibraryExA(argv[3],nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);require(library!=nullptr,"bundled Iggy unavailable");
    auto tick=GetProcAddress(library,"IggyPlayerTickRS");std::memcpy(image+0x25D7548,&tick,sizeof tick);
    if(mode=="bad-signature")image[0x199D3B0]=std::byte{0};
    if(mode=="bad-import")std::memset(image+0x25D7548,0,8);
    if(mode=="create-failure")fail_create=3;if(mode=="enable-failure")fail_enable=3;
    aiming_hud::Runtime runtime;
    const bool installed=runtime.install(reinterpret_cast<std::uintptr_t>(image),size);
    if(mode=="normal")
    {require(installed&&runtime.ready()&&created==3&&activated==3,"native signatures or ABI do not match");
        require(runtime.install(reinterpret_cast<std::uintptr_t>(image),size)&&created==3,"duplicate installation");
        require(runtime.opacity_percent()==64,"slider default");runtime.request_opacity(0);require(runtime.opacity_percent()==0,"slider hidden");runtime.request_opacity(200);require(runtime.opacity_percent()==100,"slider bounds");
        require(runtime.requested(),"requested default is not enabled");runtime.request(false);require(!runtime.requested(),"disable failed");
        aiming_hud::RuntimeTestAccess::lifecycle(runtime);}
    else
    {require(!installed&&!runtime.ready(),"failed install enabled adapter");
        if(fail_create)require(removed==2,"partial create not rolled back");
        if(fail_enable)require(disabled==3,"partial activation not disabled");}
    std::cout<<mode<<": "<<checks<<" HUD installation checks passed\n";
}
