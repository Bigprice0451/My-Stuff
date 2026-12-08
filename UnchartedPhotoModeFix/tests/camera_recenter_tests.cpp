#include "../src/native_camera_recenter.hpp"
#include <cstdio>
#include <cstdlib>
extern "C" void camera_recenter_fixture(void *,void *,void *);
static unsigned checks=0;
static void require(bool ok,const char *why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
template<class T>static void put(std::uintptr_t p,const T &v){std::memcpy(reinterpret_cast<void *>(p),&v,sizeof(v));}
int main()
{
    using namespace native_camera_recenter;
    auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x7100000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    require(base!=0,"private native fixture image allocated");
    const std::uint8_t gate[]{0x44,0x38,0x35,0x58,0xA2,0xEF,0x02,0x0F,0x84,0x99,0x0D,0,0};
    const std::uint8_t cleanup[]{0x49,0x8D,0x8F,0x30,0x03,0,0,0xE8,0x1B,0x87,0,0,0x49,0x8D,0x8F,0x08,0x05,0,0,0xE8,0x5F,0xEA,0xA1,0xFF};
    std::memcpy(reinterpret_cast<void *>(base+0x7790D3),gate,sizeof(gate));
    std::memcpy(reinterpret_cast<void *>(base+0x779E79),cleanup,sizeof(cleanup));
    put(base+0x2985388+0x1F0,base+0x71FB10);put(base+0x298E820+0x1F0,base+0x7783B0);
    Runtime runtime;require(!runtime.install(base,false),"unverified image rejected");
    require(runtime.install(base,true)&&runtime.ready(),"exact guarded hook installs with real MinHook");
    // Replace only the two continuation bodies in this private allocation.
    // MOV [R12], result; RET preserves registers/flags for the assembly fixture.
    const std::uint8_t regular[]{0x41,0xC7,0x04,0x24,0,0,0,0,0xC3};
    auto skip=std::to_array(regular);skip[4]=1;
    std::memcpy(reinterpret_cast<void *>(base+0x7790E0),regular,sizeof(regular));
    std::memcpy(reinterpret_cast<void *>(base+0x779E79),skip.data(),skip.size());
    put(base+0x3673332,std::uint8_t{1});
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void *>(base),0x7100000);
    std::array<std::byte,0x300> camera{};
    std::array<std::byte,0x180> player{};
    std::array<std::byte,16> handle{};
    const auto cp=reinterpret_cast<std::uintptr_t>(camera.data());
    constexpr std::uint32_t generation=23;
    put(cp+0x108,handle.data());put(cp+0x110,generation);
    put(reinterpret_cast<std::uintptr_t>(handle.data())+8,player.data());
    put(base+camera_outfit::player_handle_rva,handle.data());
    put(base+camera_outfit::player_handle_rva+8,generation);
    put(reinterpret_cast<std::uintptr_t>(player.data()),base+camera_outfit::player_vtable_rva);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0xBC,generation);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0x170,camera_outfit::western_chloe_type);
    struct Report{std::uint32_t skipped=9,padding=0;std::uint64_t rax=0,r11=0,flags=0;std::array<std::array<std::uint64_t,2>,6> simd{};};
    const auto check=[&](std::uintptr_t type,std::uint32_t id,std::uint32_t player,bool expected)
    {
        put(cp,type);put(cp+0x11C,id);put(cp+0x128,player);Report report{};
        camera_recenter_fixture(camera.data(),reinterpret_cast<void *>(base+0x7790D3),&report);
        require(report.skipped==unsigned(expected),"only the requested native camera scenarios skip later recentering");
        require(report.rax==0x1234567890abcdefULL&&report.r11==0xfedcba0987654321ULL,"mid-function scratch registers preserved");
        if(expected)require((report.flags&1)!=0,"bypass restores incoming flags");
        for(const auto &v:report.simd)require(v==std::array<std::uint64_t,2>{0x0123456789abcdefULL,0xfedcba9876543210ULL},"all volatile vector registers preserved");
    };
    check(base+0x298E820,action_camera::ordinary_settings,0,false);
    runtime.request(true);
    put(cp+0x108,static_cast<void *>(nullptr));
    for(auto id:{action_camera::ordinary_settings,action_camera::sri_den_settings,action_camera::ledge_hang_settings})check(base+0x298E820,id,0,true);
    check(base+0x2985388,123,0,true);
    check(base+0x298E820,123,0,false);check(base+0x2992170,action_camera::ordinary_settings,0,false);
    check(base+0x298E820,action_camera::ordinary_settings,1,false);
    runtime.request(false);check(base+0x298E820,action_camera::ordinary_settings,0,false);
    require(native_camera_recenter_state.hits==4,"one shared toggle controls both native controller types");
    runtime.request(true);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0x170,std::uint32_t{0x1AF14BC6});
    check(base+0x298E820,action_camera::ordinary_settings,0,false);
    check(base+0x2985388,123,0,false);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0x170,std::uint32_t{0x12345678});
    check(base+0x298E820,action_camera::ordinary_settings,0,true);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0x170,std::uint32_t{0});
    check(base+0x298E820,action_camera::ordinary_settings,0,false);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0x170,camera_outfit::western_chloe_type);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0xBC,generation+1);
    check(base+0x298E820,action_camera::ordinary_settings,0,false);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0xBC,generation);
    runtime.request_outfit_gate(false);
    put(reinterpret_cast<std::uintptr_t>(player.data())+0x170,std::uint32_t{0x1AF14BC6});
    check(base+0x298E820,action_camera::ordinary_settings,0,true);
    runtime.request_outfit_gate(true);
    check(base+0x298E820,action_camera::ordinary_settings,0,false);
    MH_DisableHook(reinterpret_cast<void *>(base+0x7790D3));MH_RemoveHook(reinterpret_cast<void *>(base+0x7790D3));
    VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
    std::printf("Camera recentering: %u native detour and register-preservation checks passed\n",checks);
}
