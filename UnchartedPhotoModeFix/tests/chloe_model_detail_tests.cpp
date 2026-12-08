#include "../src/chloe_model_detail.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
namespace fixture
{
using namespace chloe_model_detail;
using Copy=void (*)(void *,void *,void *,std::uint32_t,std::uint64_t);
Copy callback=nullptr;
std::uintptr_t base=0;
unsigned checks=0,created=0,disabled=0,calls=0;
bool fail_create=false,fail_enable=false;
void require(bool good,const char *message){++checks;if(!good){std::cerr<<message<<'\n';std::exit(1);}}
void native_copy(void *source,void *frame,void *detail,std::uint32_t index,std::uint64_t frame_id)
{
    require(frame!=detail&&index==7&&frame_id==0x1122334455667788ULL,"native copy ABI changed");
    std::memcpy(detail,static_cast<std::uint8_t *>(source)+0x100,0xB0);++calls;
}
Copy caller_at(std::uintptr_t return_rva)
{
    // Forward all five arguments and give the detour a real native return site.
    const std::array<std::uint8_t,31> stub{0x48,0x83,0xEC,0x38,
        0x48,0x8B,0x44,0x24,0x60,0x48,0x89,0x44,0x24,0x20,
        0x48,0xB8,0,0,0,0,0,0,0,0,0xFF,0xD0,0x48,0x83,0xC4,0x38,0xC3};
    auto code=reinterpret_cast<std::uint8_t *>(base+return_rva-26);
    std::memcpy(code,stub.data(),stub.size());std::memcpy(code+16,&callback,8);
    FlushInstructionCache(GetCurrentProcess(),code,stub.size());return reinterpret_cast<Copy>(code);
}
void original_bytes(const std::vector<char> &file,unsigned rva,unsigned count)
{
    const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data());
    const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data()+dos->e_lfanew);
    const auto sections=IMAGE_FIRST_SECTION(nt);
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i)
    {
        const auto &s=sections[i];
        if(rva>=s.VirtualAddress&&rva-s.VirtualAddress+count<=s.SizeOfRawData)
        {auto offset=s.PointerToRawData+rva-s.VirtualAddress;require(offset+count<=file.size(),"PE range");
            std::memcpy(reinterpret_cast<void *>(base+rva),file.data()+offset,count);return;}
    }
    require(false,"native fixture section missing");
}
}
MH_STATUS WINAPI MH_Initialize(){return MH_OK;}
MH_STATUS WINAPI MH_CreateHook(void *,void *replacement,void **original)
{++fixture::created;if(fixture::fail_create)return MH_ERROR_MEMORY_ALLOC;
 fixture::callback=reinterpret_cast<fixture::Copy>(replacement);*original=reinterpret_cast<void *>(&fixture::native_copy);return MH_OK;}
MH_STATUS WINAPI MH_EnableHook(void *){return fixture::fail_enable?MH_ERROR_MEMORY_PROTECT:MH_OK;}
MH_STATUS WINAPI MH_DisableHook(void *){++fixture::disabled;return MH_OK;}
MH_STATUS WINAPI MH_RemoveHook(void *){return MH_OK;}
int main(int argc,char **argv)
{
    using namespace fixture;
    require(argc==3,"hash-checked native fixture required");const std::string scenario=argv[1];
    constexpr std::size_t size=0x3EF0000;
    base=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));require(base!=0,"fixture allocation");
    std::ifstream input(argv[2],std::ios::binary);const std::vector<char> file{std::istreambuf_iterator<char>(input),{}};
    require(file.size()>1024,"fixture missing");
    for(auto at:{0x1930990u,0x181B687u,0x1930A51u,0x193147Au,0x19314C9u})original_bytes(file,at,40);
    if(scenario=="bad-signature")write(reinterpret_cast<void *>(base),0x1930A51,std::uint8_t{0});
    if(scenario=="bad-visibility-signature")write(reinterpret_cast<void *>(base),0x193147A,std::uint8_t{0});
    fail_create=scenario=="create-failure";fail_enable=scenario=="enable-failure";
    Runtime runtime;const bool installed=runtime.install(base,size);
    if(scenario!="normal")
    {
        require(!installed&&!runtime.ready(),"unsupported activation accepted");
        if(scenario=="bad-signature"||scenario=="bad-visibility-signature")require(created==0,"signature failure installed a hook");
        if(fail_enable)require(disabled==1,"activation did not roll back");
        std::cout<<scenario<<": "<<checks<<" checks passed\n";return 0;
    }
    require(installed&&runtime.ready(),runtime.error()?runtime.error():"install");
    require(!runtime.requested(),"detail upgrade must be opt-in");
    runtime.request(true);
    const auto call=caller_at(0x181B68F);const auto other_call=caller_at(0x19678B6);
    alignas(16) std::array<std::uint8_t,0x280> player{};
    alignas(16) std::array<std::uint8_t,0x30> visual{},indirect{};
    alignas(16) std::array<std::uint8_t,0x250> group{};
    alignas(16) std::array<std::array<std::uint8_t,0x280>,4> models{};
    alignas(16) std::array<std::uint8_t,0xB0> detail{};
    alignas(16) std::array<std::uint8_t,0xE0> frame{};
    const std::array<float,5> distances{0,1,4,15,0};
    write(player.data(),0,base+0x2A4BFE8);write(player.data(),0xBC,std::uint32_t{123});write(player.data(),0x170,std::uint32_t{0x3F334972});
    write(player.data(),0x198,visual.data());write(visual.data(),8,group.data());write(visual.data(),0x14,std::uint32_t{1});
    write(group.data(),0x242,std::uint8_t{4});write(indirect.data(),8,player.data());
    write(reinterpret_cast<void *>(base),0x3EEBE80,indirect.data());write(reinterpret_cast<void *>(base),0x3EEBE88,std::uint32_t{123});
    for(unsigned i=0;i<4;++i)
    {
        auto &m=models[i];m.fill(0x5a);write(m.data(),0x250,std::uint32_t{123});write(m.data(),0x110,i);
        write(m.data(),0x114,distances[i]);write(m.data(),0x118,distances[i+1]);
        write(group.data(),i*0x20,m.data());write(group.data(),i*0x20+0x10,m.data());
    }
    const auto baseline=models;
    auto run=[&](unsigned i,Copy dispatch){dispatch(models[i].data(),frame.data(),detail.data(),7,0x1122334455667788ULL);};
    for(unsigned i=0;i<4;++i)
    {
        run(i,call);
        for(unsigned b=0;b<detail.size();++b)
            if(i==3||b<0x14||b>=0x1C)require(detail[b]==baseline[i][b+0x100],"unrelated render field changed");
        require(read<float>(detail.data(),0x14)==(i==0?0.f:15.f),"high-detail start range");
        require(read<float>(detail.data(),0x18)==(i==3?0.f:15.f),"high-detail end range");
    }
    require(models==baseline,"source model or native distances mutated");
    require(runtime.applied()==3,"fallback must remain native");
    runtime.request(false);run(0,call);require(std::memcmp(detail.data(),baseline[0].data()+0x100,detail.size())==0,"disable did not restore native copy");
    runtime.request(true);run(0,other_call);require(std::memcmp(detail.data(),baseline[0].data()+0x100,detail.size())==0,"non-main render copy modified");
    auto reject=[&](const char *why){run(0,call);require(read<float>(detail.data(),0x18)==1,why);};
    write(player.data(),0x170,std::uint32_t{9});reject("another player type modified");write(player.data(),0x170,std::uint32_t{0x3F334972});
    write(player.data(),0xBC,std::uint32_t{124});reject("stale player generation accepted");write(player.data(),0xBC,std::uint32_t{123});
    write(models[0].data(),0x250,std::uint32_t{124});reject("NPC instance modified");write(models[0].data(),0x250,std::uint32_t{123});
    write(group.data(),0,models[1].data());reject("source not in Chloe visual group accepted");write(group.data(),0,models[0].data());
    write(group.data(),0x242,std::uint8_t{17});reject("unbounded LOD list accepted");write(group.data(),0x242,std::uint8_t{4});
    write(visual.data(),0x14,std::uint32_t{33});reject("unbounded group list accepted");write(visual.data(),0x14,std::uint32_t{1});
    write(group.data(),0x10,static_cast<void *>(nullptr));reject("missing high-detail asset accepted");write(group.data(),0x10,models[0].data());
    write(models[3].data(),0x114,std::numeric_limits<float>::quiet_NaN());reject("nonfinite far threshold accepted");write(models[3].data(),0x114,15.f);
    for(unsigned i=0;i<10000;++i){runtime.request(i%2==0);run(0,call);require(read<float>(detail.data(),0x18)==(i%2==0?15.f:1.f),"repeated toggle accumulated stale changes");}
    require(models==baseline,"repeated toggles modified source");
    require(calls==10014,"native copy call lost or duplicated");
    std::cout<<"normal: "<<checks<<" checks passed\n";
}
