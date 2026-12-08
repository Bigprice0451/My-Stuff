#include "../src/native_lockpick_camera.hpp"
#include <fstream>
#include <iterator>
#include <vector>
#include <cstdio>
#include <cstdlib>

static unsigned checks=0;
static void require(bool ok,const char *message)
{++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
static void unused_hook(){}

int main(int argc,char **argv)
{
    using namespace action_camera;
    require(argc==2,"hash-checked native PE required");
    std::ifstream stream(argv[1],std::ios::binary);
    std::vector<char> file{std::istreambuf_iterator<char>(stream),{}};
    require(file.size()>1024,"native PE readable");
    auto *dos=reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data());
    auto *nt=reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data()+dos->e_lfanew);
    const auto size=nt->OptionalHeader.SizeOfImage;
    auto *image=static_cast<std::byte *>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    require(image!=nullptr,"isolated image allocated");
    const auto base=reinterpret_cast<std::uintptr_t>(image);
    const auto *section=IMAGE_FIRST_SECTION(nt);
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i,++section)
    {
        require(section->VirtualAddress+section->SizeOfRawData<=size&&
            section->PointerToRawData+section->SizeOfRawData<=file.size(),"PE section bounds");
        std::memcpy(image+section->VirtualAddress,file.data()+section->PointerToRawData,section->SizeOfRawData);
    }
    for(auto vt:{0x2985388u,0x298E820u})for(auto offset:{0x1F0u,0x2F8u,0x300u,0x308u})
    {auto *pointer=reinterpret_cast<std::uintptr_t *>(image+vt+offset);*pointer=base+*pointer-nt->OptionalHeader.ImageBase;}
    FlushInstructionCache(GetCurrentProcess(),image,size);
    require(MH_Initialize()==MH_OK,"real MinHook initializes");
    void *unused=nullptr;
    require(MH_CreateHook(image+0x1D5560,reinterpret_cast<void *>(&unused_hook),&unused)==MH_ERROR_UNSUPPORTED_FUNCTION,
        "reproduce unsupported AVX kernel entry with bundled MinHook");
    Runtime runtime;
    require(runtime.install(base,size)&&runtime.ready()&&runtime.settling_ready(),"all seven base hooks and separate call hook install with real MinHook");
    require(image[0x7204F6]==std::byte{0xE9}&&image[0x1D5560]==std::byte{0x48},"call site detoured while original kernel stays untouched");
    // A callable wrapper around the actual hooked CALL site. Copy arguments
    // five/six into native outgoing stack slots, then execute the production
    // JMP/push-return/tail-jump relay. Its return lands at exact RVA 7204FB.
    const unsigned char prefix[]={0x48,0x83,0xEC,0x38,
        0x48,0x8B,0x44,0x24,0x60,0x48,0x89,0x44,0x24,0x20,
        0x48,0x8B,0x44,0x24,0x68,0x48,0x89,0x44,0x24,0x28};
    const unsigned char suffix[]={0x48,0x83,0xC4,0x38,0xC3};
    std::memcpy(image+0x7204F6-sizeof(prefix),prefix,sizeof(prefix));
    std::memcpy(image+0x7204FB,suffix,sizeof(suffix));
    FlushInstructionCache(GetCurrentProcess(),image+0x7204DE,34);
    using Damp=void *(*)(void *,void *,const void *,const void *,float,float);
    const auto patched=reinterpret_cast<Damp>(image+0x7204DE),native=reinterpret_cast<Damp>(image+0x1D5560);
    std::array<std::byte,0x7200> camera{};
    const auto type=base+0x2985388;std::memcpy(camera.data(),&type,8);
    // Since 1.0.9 the default-on outfit gate needs the current player's
    // generation-checked handle. This isolated PE has no live game player.
    std::array<std::byte,0x180> player{};
    std::array<std::uintptr_t,2> indirect{0,reinterpret_cast<std::uintptr_t>(player.data())};
    const auto handle=reinterpret_cast<std::uintptr_t>(indirect.data());
    const std::uint32_t generation=7;
    const auto player_vtable=base+camera_outfit::player_vtable_rva;
    std::memcpy(image+camera_outfit::player_handle_rva,&handle,sizeof(handle));
    std::memcpy(image+camera_outfit::player_handle_rva+8,&generation,sizeof(generation));
    std::memcpy(player.data(),&player_vtable,sizeof(player_vtable));
    std::memcpy(player.data()+0xBC,&generation,sizeof(generation));
    std::memcpy(player.data()+0x170,&camera_outfit::western_chloe_type,sizeof(std::uint32_t));
    number(camera.data()+0x5C0,yaw_minimum,-180.f);number(camera.data()+0x5C0,yaw_maximum,180.f);
    auto *velocity=camera.data()+0x7030;
    runtime.request_ledge(true,false);
    for(int fps:{30,60,120,144})
    {
        Vector ordinary{2,3,4,1},faster=ordinary,to{0,1,1,1},normal_velocity{};
        std::memset(velocity,0,16);
        for(int step=0;step<fps/2;++step)
        {
            Vector a{},b{};
            require(native(normal_velocity.data(),a.data(),ordinary.data(),to.data(),1.f/fps,3.f)==a.data(),"native return ABI");
            require(patched(velocity,b.data(),faster.data(),to.data(),1.f/fps,3.f)==b.data(),"patched return/stack ABI");
            for(unsigned channel:{0u,2u,3u})require(a[channel]==b[channel],"unrelated channels changed by real relay");
            require(b[1]>=to[1]-.0001f&&b[1]<=faster[1]+.0001f,"real relay overshot/reversed");
            ordinary=a;faster=b;
        }
        require(faster[1]-to[1]<(ordinary[1]-to[1])*.35f,"real detour fails faster settling");
    }
    auto check_outfit_result=[&](bool native_expected)
    {
        Vector from{1,3,4,1},to{0,1,2,1},a{},b{},nv{};std::memset(velocity,0,16);
        native(nv.data(),a.data(),from.data(),to.data(),1.f/120,3.f);
        patched(velocity,b.data(),from.data(),to.data(),1.f/120,3.f);
        require(native_expected?a==b:b[1]<a[1],"outfit toggle preserves real detour eligibility");
        for(unsigned channel:{0u,2u,3u})require(a[channel]==b[channel],"outfit switch changed other channels");
    };
    std::memcpy(player.data()+0x170,&camera_outfit::sari_chloe_type,sizeof(std::uint32_t));
    check_outfit_result(true);
    runtime.request_outfit_gate(false);check_outfit_result(false);
    std::memcpy(player.data()+0x170,&camera_outfit::western_chloe_type,sizeof(std::uint32_t));
    check_outfit_result(false);
    runtime.request_outfit_gate(true);check_outfit_result(false);
    runtime.request_ledge(false,false);
    Vector from{1,3,4,1},to{0,1,2,1},a{},b{},v{},nv{};std::memcpy(velocity,v.data(),16);
    native(nv.data(),a.data(),from.data(),to.data(),1.f/120,3.f);
    patched(velocity,b.data(),from.data(),to.data(),1.f/120,3.f);
    require(a==b&&std::memcmp(nv.data(),velocity,16)==0,"toggle off preserves native result and velocity");
    require(MH_DisableHook(image+0x7204F6)==MH_OK,"isolated detour disables");
    require(image[0x7204F6]==std::byte{0xE8},"native CALL restored");
    std::printf("Real camera installation/relay: %u checks passed at 30/60/120/144 FPS.\n",checks);
    // Process teardown owns the pinned MinHook trampolines and isolated image.
}
