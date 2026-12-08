#include <Windows.h>
#include <vector>
#include <fstream>
#include <iterator>
#include <iostream>
#include <cstdlib>
#include "../src/exploration_camera.hpp"
static unsigned checks=0;
static void require(bool ok,const char *message){++checks;if(!ok){std::cerr<<message<<'\n';std::exit(1);}}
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
    require(argc==2,"game fixture path required");
    const auto base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x7047000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    require(base!=0,"fixture image");
    std::ifstream input(argv[1],std::ios::binary);const std::vector<char> file{std::istreambuf_iterator<char>(input),{}};
    for(auto rva:{0x1D00324u,0x1D03AE8u,0x1E8D731u,0x1C81960u})copy_native(file,base,rva,32);
    Block player_handle,player,animation,data,machine,current,descriptor,camera_handle,camera,manager_handle,manager,head,node,cinema;
    put(base,0x371A340,base+0x2B63370);put(base,0x6C66478,cinema.at());
    put(base,0x3EEBE80,player_handle.at());put(base,0x3EEBE88,7u);put(player_handle.at(),8,player.at());
    put(player.at(),0,base+0x2A4BFE8);put(player.at(),0xBC,7u);put(player.at(),0x170,0x3F334972u);
    put(player.at(),0x1A0,animation.at());put(animation.at(),0x20,data.at());
    const std::array<float,16> root{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};put(data.at(),0x1C0,root);
    put(player.at(),0xC0,machine.at());put(machine.at(),0,current.at());put(current.at(),0x10,descriptor.at());put(descriptor.at(),0x18,0xE1939F43u);
    put(base,0x697AD50,manager_handle.at());put(base,0x697AD58,22u);put(manager_handle.at(),8,manager.at());put(manager.at(),0xBC,22u);
    put(manager.at(),0x100,head.at());put(head.at(),0,node.at());put(node.at(),0,head.at());put(node.at(),0x10,camera_handle.at());put(node.at(),0x18,8u);
    put(camera_handle.at(),8,camera.at());put(camera.at(),0,base+0x298E820);put(camera.at(),0xBC,8u);put(camera.at(),0x108,player_handle.at());
    put(camera.at(),0x110,7u);put(camera.at(),0x11C,0x4D6F85DEu);
    using namespace exploration_camera;
    const Vector back{0,0,-1,0},focus{0,1.45f,0,1};
    const Framing native{{0,1.7f,-3.f,1},{0,1.4f,0,1}};
    put(camera.at(),0x330,back);
    auto reader=read;
    auto eligible=[&]{Context value{};return context(reader,base,value);};
    require(eligible(),"exact standard walking camera qualifies");
    for(auto sid:standard_profiles){put(camera.at(),0x11C,sid);require(eligible(),"known normal camera preset");}
    put(camera.at(),0x11C,0x4D6F85DEu);
    for(auto sid:{0x081ECE4Du,0xAA4641E2u,0x91FA4BFDu,0u})
    {put(camera.at(),0x11C,sid);require(!eligible(),"lockpick/hang/crouch/unknown rejected");}
    put(camera.at(),0x11C,0x4D6F85DEu);
    for(auto type:{0x2985388u,0x2992170u,0x2981C98u})
    {put(camera.at(),0,base+type);require(!eligible(),"ledge/aim/cinematic rejected");}
    put(camera.at(),0,base+0x298E820);
    for(auto state:{0x25D76468u,0xD69DCC37u,0xA92FAAF1u,0xAB4D428Cu})
    {put(descriptor.at(),0x18,state);require(!eligible(),"script/ledge/inspection/journal rejected");}
    put(descriptor.at(),0x18,0xE1939F43u);
    put(base,0x3EC258C,std::uint8_t{1});require(!eligible(),"Photo Mode rejected");put(base,0x3EC258C,std::uint8_t{0});
    put(base,0x371A348,4u);require(!eligible(),"movie rejected");put(base,0x371A348,0u);
    put(cinema.at(),0xA8,std::uint8_t{1});put(cinema.at(),0xB0,-0x4000000000000000LL);
    require(!eligible(),"unknown cinematic publication rejected");put(cinema.at(),0xA8,std::uint8_t{0});
    put(machine.at(),8,current.at());require(!eligible(),"pending state rejected");put(machine.at(),8,std::uintptr_t{0});
    put(node.at(),0,node.at());require(!eligible(),"cyclic camera list bounded");put(node.at(),0,head.at());
    put(player.at(),0xBC,99u);require(!eligible(),"stale player rejected");put(player.at(),0xBC,7u);
    const auto original_camera=camera.bytes;
    for(int fps:{30,60,120,144})
    {
        Runtime runtime;require(runtime.request(base,100),"shot starts");
        unsigned references=0;
        const auto reference=[&](Framing &result){++references;result=native;return true;};
        Vector previous=native.eye,settled{};
        for(int frame=0;frame<=fps*9;++frame)
        {
            const double now=100.+double(frame)/fps;
            Vector eye=native.eye,target=native.target;
            runtime.apply(base,camera.bytes.data(),eye.data(),focus.data(),back.data(),now,reference);
            runtime.apply(base,camera.bytes.data(),target.data(),focus.data(),back.data(),now,reference);
            for(unsigned axis=0;axis<3;++axis)require(std::abs(eye[axis]-previous[axis])<.5f,"smooth exploration entry/exit");
            if(frame==fps)settled=eye;
            if(frame>fps&&frame<fps*7)require(eye==settled,"full close view holds through seven seconds");
            if(frame==fps*9)require(!runtime.active()&&eye==native.eye&&target==native.target,"native exploration restored exactly");
            previous=eye;
        }
        require(references==1,"inverse candidates cannot rearm or extend timer");
        require(camera.bytes==original_camera,"native controller and lens untouched");
        require(runtime.request(base,200),"new shot starts");
        Vector eye=native.eye;
        runtime.apply(base,camera.bytes.data(),eye.data(),focus.data(),back.data(),200,reference);
        eye=native.eye;runtime.apply(base,camera.bytes.data(),eye.data(),focus.data(),back.data(),200.5,reference);
        require(runtime.active(),"shot active before ledge");
        put(descriptor.at(),0x18,0xD69DCC37u);
        eye=native.eye;runtime.apply(base,camera.bytes.data(),eye.data(),focus.data(),back.data(),200.6,reference);
        require(!runtime.active()&&eye==native.eye,"jump to ledge during hold relinquishes output immediately");
        put(descriptor.at(),0x18,0xE1939F43u);
        require(runtime.request(base,300),"restart after takeover");
        put(camera.at(),0,base+0x2992170);runtime.validate(base);
        require(!runtime.active(),"aiming cancels shot before another curve");
        put(camera.at(),0,base+0x298E820);
        require(runtime.request(base,400),"restart for early return");
        for(int frame=0;frame<=fps;++frame){eye=native.eye;runtime.apply(base,camera.bytes.data(),eye.data(),focus.data(),back.data(),400.+double(frame)/fps,reference);}
        require(runtime.request(base,401),"second press requests early return");
        for(int frame=1;frame<=fps;++frame){eye=native.eye;runtime.apply(base,camera.bytes.data(),eye.data(),focus.data(),back.data(),401.+double(frame)/fps,reference);}
        require(!runtime.active()&&eye==native.eye,"early return finishes without stacked timer");
    }
    VirtualFree(reinterpret_cast<void *>(base),0,MEM_RELEASE);
    std::cout<<checks<<" exploration eligibility, takeover, native output and timing checks passed\n";
}
